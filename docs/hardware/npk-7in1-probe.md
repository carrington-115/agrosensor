<!-- SPDX-License-Identifier: CC-BY-4.0 -->

# 7-in-1 RS485 Soil Probe

Industrial 5-pin soil probe. 316L stainless pins, 68 mm, ABS + epoxy sealed to
IP68, 2 m cable, 4.5–30 V DC supply.

**Interface:** RS485, Modbus RTU, **9600 baud**, 8N1, default slave address
`0x01`. Driven through a **bare MAX485** breakout — see
[converter selection](#converter-selection).

> **⚠ The manual says 4800. The device answers at 9600.**
>
> A bench sweep found the unit in hand responds only at 9600; 4800 produced
> nothing at all. Both rates are in circulation for these probes — the manual
> describes a different firmware revision. If a future probe is silent, sweep
> the baud rate before suspecting anything else.

---

## ⚠ The one thing you must internalise: N, P and K are not measured

The probe has **no chemistry that isolates nitrogen, phosphorus or potassium
ions.** It measures bulk electrical conductivity and back-calculates all three
from it with a linear fit (`N = coefficient × EC + offset`).

The datasheet confirms this in two places. It states NPK is "measured by national
standard instruments and input" — the real numbers come from a lab and are
programmed in as calibration. And in the register map the N/P/K registers are
read/**write**, defaulting to the raw conductivity value until you write your own
coefficient and deviation values, for which there are dedicated IEEE-754
floating-point registers.

**Out of the box, N, P and K are one EC measurement wearing three different
scaling factors.**

Two consequences the firmware is built around:

1. **Dry soil reads zero nitrogen.** No moisture → no ion conduction → EC ≈ 0 →
   derived NPK collapses to 0. This is correct behaviour, not a fault. There is a
   dedicated unit test asserting that such a frame decodes as **valid**
   (`test_dry_soil_zero_npk_is_valid_not_a_fault`), because treating it as a
   failure would make every node in dry soil raise a false alarm.
2. **Absolute mg/kg values are close to meaningless** without calibration against
   soil-lab results for *your* soil. They are genuinely useful for **relative
   trends** — same probe, same field, tracked over time. Every reading therefore
   carries `npkEstimated`, which propagates into the telemetry `quality` block so
   nothing downstream builds fertiliser recommendations on uncalibrated numbers.

### Trust tiers

| Parameter | Status | Spec |
|---|---|---|
| Moisture | **Trust** — dielectric/FDR, the accepted method for volumetric water content | ±2–3% |
| Temperature | **Trust** — built-in probe | ±0.5 °C |
| EC | **Trust** — measured directly across the pins | 0–20000 µS/cm, ±3% FS |
| pH | **Rough** — range only 3–9, drifts | resolution 0.1, ±0.3 |
| N, P, K | **Estimated from EC** — see above | not independently specified |

---

## Modbus register map

Function `0x03`, read 7 holding registers from `0x0000`.

**Request** — `01 03 00 00 00 07 04 08` (the last two bytes are CRC-16, low byte
first). This exact frame is the anchor test for `lib/ModbusFrame`.

**Response** — 19 bytes: `[addr][func][byte-count=14][14 data bytes][crc-lo][crc-hi]`

| Register | Value | Scaling |
|---|---|---|
| `0x0000` | Moisture | ÷10 → % |
| `0x0001` | Temperature | ÷10 → °C — **signed** |
| `0x0002` | Conductivity | µS/cm as-is |
| `0x0003` | pH | ÷10 |
| `0x0004` | Nitrogen | mg/kg (EC-derived) |
| `0x0005` | Phosphorus | mg/kg (EC-derived) |
| `0x0006` | Potassium | mg/kg (EC-derived) |

Registers `0x0007` (salinity) and `0x0008` (TDS) exist but the manual marks them
**"for reference only"**, so salinity is derived from EC instead:
`dS/m = µS/cm ÷ 1000`.

Writable config registers: device address `0x07D0`, baud rate `0x07D1`, plus the
NPK calibration coefficients. Changing the address lets several probes share one
RS485 bus; broadcast address `0xFF` reaches a single unit whose address you don't
know.

---

## Two bugs in the vendor's sample code

Both are fixed in `lib/SoilProbe`, and both have dedicated regression tests so
they cannot come back.

### 1. Negative temperatures decode as garbage

The vendor's Arduino **and** Python samples read the temperature register into an
*unsigned* 16-bit value. Below 0 °C the probe sends two's complement, so
`0xFF9B` (−10.1 °C) reads as roughly **6549 °C**.

Fix: cast register `0x0001` to `int16_t` **before** dividing by 10.
Test: `test_negative_temperature_is_sign_extended`.

### 2. The Arduino sample never checks the CRC

It just reads the bytes. The Python version does verify. RS485 in a wet field
picks up noise, and an unchecked frame will occasionally hand you a
plausible-looking wrong number — worse than a detected error, because nothing
downstream can tell it is wrong.

Fix: CRC verification is mandatory in `modbus::verifyResponse`; a structurally
valid but corrupt frame yields no reading at all.
Test: `test_corrupt_frame_yields_no_reading`.

### Also

The sample polls and then blocks on `available()`. Allow the probe ~1 s to answer
(`SOIL_TIMEOUT_MS`). If you ever bus several probes, poll round-robin with a gap
so replies don't collide.

---

## Wiring and field handling

- **⚠ Watch polarity** on both power and the A/B differential pair. The manual
  explicitly warns that wrong wiring can **destroy the device**.
- The module is a **bare MAX485** — the firmware must drive DE/RE or the probe
  never answers. See [converter selection](#converter-selection) below.
- It is a **5 V** part. The ESP8266 is **not** 5 V tolerant, so RO needs a
  divider into D7 — see [`wiring.md`](wiring.md).
- **Tie all grounds**, including the probe supply's negative. RS485 is
  differential but not ground-free.
- Insert the pins **fully** into the soil. Don't force them into stony or hard
  ground, and never pull the probe out by the cable.
- Allow **up to 5 minutes** stabilisation after insertion. Readings inside that
  window are flagged `stabilising` rather than discarded (`STABILISATION_MS`), so
  you can watch them converge.
- Per-reading response time is under a second.
- The manual recommends recalibration roughly **monthly**, more often in
  difficult soils.

### Converter selection

The probe speaks RS485; the ESP8266 speaks TTL UART. Something has to sit
between them, and the choice of *what* is the one hardware decision that reaches
into the firmware.

**Fitted: a bare MAX485 breakout**, with RO, RE, DE and DI all brought out.

Those four pins are not four of a kind, and the distinction is the whole story:

| Pin | Role | Goes to |
|---|---|---|
| **RO** — Receiver Out | **data** | D7, via divider |
| **DI** — Driver In | **data** | D1 |
| **DE** — Driver Enable (active HIGH) | **control** | D0 |
| **RE̅** — Receiver Enable (active LOW) | **control** | D0, or GND |

RO and DI are the serial pair; an auto-flow module has them too, just
silkscreened `TXD`/`RXD`. **The only real difference between the two module types
is whether DE and RE̅ are exposed.** Same transceiver inside either way — an
auto-flow board simply wires them to a transistor that senses the TX line.

So the firmware owns bus direction here, and that is not optional: **DE undriven
sits low, the driver never turns on, and the request never reaches A/B.** The
probe hears nothing and says nothing. No baud rate fixes it, because the failure
is upstream of framing. That was the state of this firmware before
`PIN_SOIL_DE_RE` existed, and it is exactly what a silent probe looked like.

The one hazard the auto-flow module would have avoided: releasing DE before the
final stop bit has left the shift register truncates the request on the wire
while the code sees a clean send. `soil::Port::receiveMode()` guards against it
with `modbus::characterTimeUs()` — computed from the baud rate, and tested.

Level shifting is unaffected either way. The MAX485 is a 5 V part, so the
divider on RO → D7 stays.

> Record the exact silkscreen marking of the module in use here once it is in
> hand, so this section names a specific part rather than a class of part.

---

## Original analysis

*Preserved as written.*

### What it actually is

This is an **industrial 5-pin soil probe** — 316L stainless-steel pins, 68 mm
long, sealed in ABS and epoxy to IP68, on a 2 m cable, powered from anywhere in a
wide 4.5–30 V DC range. It speaks **RS485 using the Modbus-RTU protocol**, which
is why it ships with an RS485↔TTL converter so an ESP32/Arduino/Raspberry Pi can
talk to it. "7-in-1" means it reports moisture, temperature, EC (electrical
conductivity), pH, nitrogen, phosphorus, and potassium. It's a genuine field
instrument, not a hobby breakout board.

The important distinction from the pH board: that one had an onboard MCU spitting
out a simple serial text stream. This one is a **Modbus slave device** — it does
nothing until a master polls it with a properly formed binary request, then
replies with a CRC-checked binary frame. You are implementing half of an
industrial fieldbus protocol.

### How each parameter is really measured

Not all seven readings are equal. They fall into three tiers of trustworthiness.

**Genuinely measured (trust these):**

- **Moisture** — measured via the soil's dielectric constant (a capacitive/FDR
  method), which is the internationally accepted way to get volumetric water
  content. Rated ±2–3%. This is the sensor's strongest reading.
- **Temperature** — a built-in probe, rated ±0.5 °C. Note it's reported as a
  signed value: below 0 °C the manual says the value arrives as a two's-complement
  number (e.g. 0xFF9B = −10.1 °C).
- **EC (electrical conductivity)** — measured directly across the pins,
  0–20000 µS/cm, ±3% of full scale. This is the real physical quantity the probe
  is good at, and everything questionable downstream is built on it.

**Measured but weak:**

- **pH** — range is only **3–9** (not the full 0–14), resolution 0.1, accuracy
  ±0.3. On these probes pH is the least reliable of the "real" measurements and
  drifts; treat it as indicative.

**Not actually measured — inferred from EC (the big catch):**

- **Nitrogen, Phosphorus, Potassium.** This is the thing you most need to
  internalize. These probes do **not** have any chemistry that isolates N, P, or K
  ions individually. They measure bulk electrical conductivity and then
  back-calculate NPK from it using a linear formula (N = coefficient × EC +
  offset). A calibration study of this exact five-pin sensor class confirms the
  approach: correlations between EC and NPK are established from lab analysis, and
  the sensor's accuracy depends entirely on those lab results. More broadly, EC is
  used as a rapid, cheap surrogate for estimating N, P, and K, with the resulting
  EC values simply correlated to nutrient concentration.

The datasheet quietly confirms this in two places. First, it states NPK is
"measured by national standard instruments and input" — i.e. the real numbers come
from a lab and are programmed in as calibration. Second, in the register map, the
N/P/K registers are read/**write** and default to the raw conductivity value
(labelled f1/f2/f3) until you write your own coefficient and deviation values
(there are dedicated IEEE-754 floating-point coefficient registers for each). Out
of the box, **N, P, and K are essentially the same EC measurement wearing three
different scaling factors.** That's why the vendor's own page warns that dry soil
reads zero nitrogen — no moisture means no ion conduction, means EC ≈ 0, means the
derived NPK collapses to 0.

Practical implication: the raw NPK numbers in mg/kg are close to meaningless in
absolute terms unless you calibrate the probe against real soil-lab results for
*your* soil. What they're genuinely useful for is **relative trends** — same
probe, same field, comparing plots or tracking change over time. If you need true
fertilizer-grade N/P/K, this won't replace a soil lab. (There's active research
using ML to map EC + temperature to better NPK estimates, so the trend approach
isn't hopeless — just don't expect it from the factory scaling.)

### The Modbus-RTU communication

Settings are fixed: **4800 baud, 8 data bits, no parity, 1 stop bit (8N1)**,
default slave address `0x01`. Note this is 4800, not the 9600 from your earlier
board — a common cause of "no response."

> **[Correction, added after bench testing]** The baud rate above is what the
> manual says, and it is wrong for the unit in hand: the probe answers only at
> **9600**. Everything else in this section — the register map, the request
> frame, 8N1, address `0x01` — is unchanged, though the register map is itself
> now in doubt (see ROADMAP S1). The rest of this section is preserved as
> originally written.

You read the values as Modbus holding registers with function code `0x03`. The
request in the vendor code is:

`01 03 00 00 00 07 04 08` — address 01, function 03, start register 0x0000, read 7
registers, then CRC-16 (`04 08`).

The reply is 19 bytes: `[addr][func][byte-count=14][14 data bytes][CRC-lo][CRC-hi]`.
Each value is a big-endian 16-bit register:

| Register | Value | Scaling |
|---|---|---|
| 0x0000 | Moisture | ÷10 → % |
| 0x0001 | Temperature | ÷10 → °C (signed) |
| 0x0002 | EC | µS/cm (as-is) |
| 0x0003 | pH | ÷10 |
| 0x0004 | Nitrogen | mg/kg |
| 0x0005 | Phosphorus | mg/kg |
| 0x0006 | Potassium | mg/kg |

There are also read-only salinity (0x0007) and TDS (0x0008) registers the manual
marks "for reference only," and writable registers for device address (0x07D0),
baud rate (0x07D1), and calibration offsets. You can change the address to chain
multiple probes on one RS485 bus, and there's a broadcast address `0xFF` for
talking to a single unknown-address unit.

### Two bugs in the vendor's own sample code

Since you'll likely start from their code, two things to fix:

1. **Negative temperatures break.** Both the Arduino and Python samples read
   temperature into an *unsigned* 16-bit value. Below 0 °C the probe sends two's
   complement, so you'll get a garbage ~6500 reading. Cast register 0x0001 to a
   signed 16-bit int before dividing by 10.
2. **The Arduino sample never checks the CRC** on the response (it just reads the
   bytes). The Python version does verify CRC — mirror that on the microcontroller
   side, because RS485 in a wet field picks up noise, and an unchecked frame will
   occasionally hand you a plausible-looking wrong number.

Also: the sample polls, then blocks on `Serial2.available()`. Give the probe ~1 s
to answer, and if you bus several sensors, poll them round-robin with a short gap
so replies don't collide.

### Wiring and field notes

Watch polarity on power and on the A/B (RS485 differential) lines — the manual
explicitly warns that wrong wiring can destroy the device. Use the supplied
RS485↔TTL converter (it has automatic direction control, so you don't manage a
DE/RE pin). Insert the pins **fully** into the soil for a valid reading, don't
force them into stony/hard ground, and never yank the probe out by the cable. The
manual recommends recalibrating roughly monthly, more often in difficult soils.
Stabilization takes up to 5 minutes after insertion; response time per reading is
under a second.

### Bottom line

Trust moisture, temperature, and EC as real measurements. Treat pH as rough. Treat
N/P/K as **relative EC-derived estimates**, useful for spotting trends and
differences across your own field but not as true lab nutrient values unless you
calibrate against soil-lab results — and expect zeros in dry soil. It's a
well-built, weatherproof, industrially-integrable probe; the hardware is fine,
it's just that four of the seven "parameters" are extrapolated from one physical
measurement.

---

## How this shaped the firmware

| Finding | Consequence in code |
|---|---|
| NPK derived from EC | `Reading::npkEstimated`; the payload's flag is derived from whether lab fits are loaded, and surfaces in the `quality` block |
| Coefficient registers are read/write | `modbus` function `0x10` + `soil::Port::writeCoefficients()`, with the register address flagged unverified |
| Dry soil zeroes NPK | `Reading::likelyDry`; explicit test that such a frame is **valid**, not a fault |
| Temperature is signed | `modbus::registerI16`, with a named regression test |
| CRC unchecked in vendor code | Mandatory verification; corrupt frames yield no reading |
| pH range only 3–9 | `Reading::phInRange`; out-of-range pH is omitted from telemetry |
| Salinity register "reference only" | Derived from EC instead |
| 9600 baud, despite a manual saying 4800 | `soil::kBaud`, confirmed on hardware |
| Bare MAX485, DE/RE brought out | `PIN_SOIL_DE_RE` and `soil::Port::transmitMode()`/`receiveMode()` |
| Releasing DE early truncates the request | `modbus::characterTimeUs()`, computed and tested, not a magic delay |
| RE grounded leaves the receiver on | `modbus::findResponse` resyncs `soil::decode()` past our own echo |
| 5-minute settling | `STABILISATION_MS`, flagged not discarded |
| ~1 s response | `SOIL_TIMEOUT_MS` |
