<!-- SPDX-License-Identifier: CC-BY-4.0 -->

# Wiring

Board: **NodeMCU ESP-12E** (ESP8266). Pin definitions live in
[`include/config.h`](../../include/config.h).

---

## ⚠ Read this before applying power

**ESP8266 GPIOs are not 5 V tolerant.** Absolute maximum on an input is 3.6 V.
Both sensor boards are 5 V parts, so **every sensor-TX → ESP-RX line needs level
conditioning**, fitted *before* first power-on rather than after something stops
working.

The cheap correct fix is a resistor divider per line: 1 kΩ in series, 2 kΩ to
ground, giving ≈3.3 V from a 5 V input. A bidirectional level-shifter module works
too. Lines going the other way (ESP → sensor) are generally fine as-is, since
3.3 V clears most 5 V parts' logic-HIGH threshold.

**The RS485↔TTL converter is a 5 V part**, so its TXD needs a divider like any
other sensor line. Dropping the DE/RE pin did not drop this requirement.

**⚠ Watch polarity on the soil probe**, both on power and on the A/B differential
pair. Its manual warns that reversed wiring can destroy the device.

---

## Pin map

| Function | Pin | GPIO | Notes |
|---|---|---|---|
| 4-in-1 RX (← board TX) | D5 | 14 | 9600 baud, **via divider** |
| 4-in-1 TX (→ board RX) | D6 | 12 | only load-bearing if the board is request-response |
| Soil probe RX (← MAX485 **RO**) | D7 | 13 | 9600 baud, **via divider** |
| Soil probe TX (→ MAX485 **DI**) | D1 | 5 | 3.3 V direct, no divider |
| **Soil bus direction (→ DE/RE)** | **D0** | **16** | **+ 10 kΩ pulldown to GND** |
| Water-level power gate | D2 | 4 | drives the trace sensor's supply |
| Debug + flashing | — | 1/3 | UART0 on USB, 115200 |

**Two dividers, not one.** Both the MAX485 and the 4-in-1 are 5 V parts driving
into pins rated 3.6 V absolute maximum. D7 and D5 each need their own 1 kΩ
series + 2 kΩ to ground.

**Tie all three grounds:** NodeMCU GND, the MAX485's GND, and the probe supply's
negative. RS485 is differential but not ground-free — the receiver needs a
common-mode reference within about ±7 V. This is the easiest thing to miss once
the probe has its own supply, and it fails exactly like a firmware fault.

### Why these pins

Both sensors are ≤9600 baud, which `SoftwareSerial` handles comfortably. Using it
for both means **UART0 stays on USB for logging the whole way through** — no
`Serial.swap()`, no external USB-TTL adapter, and no boot-strap-pin risk.

Constraints the map respects:

- **GPIO16 (D0) has no interrupt support**, so it can never be a `SoftwareSerial`
  RX pin.
- **Boot-strap pins**: GPIO0 (D3) and GPIO2 (D4) must be HIGH at boot; GPIO15 (D8)
  must be LOW. All three are avoided.
- **D0/GPIO16 for DE/RE.** The module is a bare MAX485, so the firmware owns bus
  direction. D0 cannot serve as a `SoftwareSerial` RX pin — it has no interrupt —
  but DE/RE only needs a plain digital output, and unlike D3/D4/D8 it carries no
  boot-strap role. That makes it the only pin left with nothing to go wrong.

  **Tie RE and DE together** and drive both from D0: DE is active-HIGH and RE
  active-LOW, so one line does both jobs — HIGH to transmit, LOW to receive.
  Grounding RE instead works too (see below).

  **The 10 kΩ pulldown is not optional.** During reset, reflash, and the instant
  before `setup()` runs, the ESP8266's pins are inputs. Without it DE can float
  HIGH and the module will drive the bus while nothing is talking.

### The one hard rule in software

Two `SoftwareSerial` instances **cannot reliably receive at the same time**.
`main.cpp` enforces this with `listenTo()`, which enables RX on exactly one port.
Sampling is strictly sequential: drain the 4-in-1, hand RX to the probe, run one
Modbus transaction, hand it back. Breaking that discipline produces intermittent
CRC failures that look like a wiring fault.

---

## Baud rates

| Device | Baud | Source |
|---|---|---|
| 4-in-1 water board | **9600** | confirmed on hardware |
| 7-in-1 soil probe | **9600** | confirmed on hardware — **its manual says 4800** |

**The soil probe's manual is wrong about the unit we have.** A bench sweep found
it answers only at 9600; 4800 produced nothing at all. Both rates are in
circulation for these probes, so a different unit may well want 4800 — sweep the
baud before suspecting anything else.

For the 4-in-1, the symptom of a wrong rate is `[framing]` logging a climbing
`discarded` count with `lines=0`.

## RE grounded vs. driven

Both wirings work and the firmware supports either.

| | RE tied to D0 | RE tied to GND |
|---|---|---|
| Receiver during transmit | disabled | **stays on** |
| Reply buffer | just the reply | **echo of our request, then the reply** |
| Config | `PIN_SOIL_RE_GROUNDED 0` | `PIN_SOIL_RE_GROUNDED 1` |

The echo is harmless: `modbus::findResponse()` locates the reply by sliding a
window until the CRC verifies, so it skips whatever precedes it. Grounding RE is
what the bench rig does and it is one less wire to get wrong.

---

## Power

| Device | Requirement |
|---|---|
| NodeMCU | 5 V via USB, or `VIN` |
| 4-in-1 board | 5 V |
| Soil probe | 4.5–30 V DC |

Both sensors can share `VIN`. **Tie all grounds together.** Budget for
250–350 mA WiFi transmit bursts from the ESP8266 alone — USB port power is fine on
the bench, but a dedicated supply is safer in the field. Powering the probe from a
higher rail (12 V) is an option if long cable runs cause trouble.

---

## Water-level power gating

The interleaved-trace level sensor **electrolyses and corrodes under continuous
bias**. `PIN_WATER_LEVEL_POWER` (D2) energises it only around a sample: drive
high, settle ~10 ms, read, drive low.

Caveat for Phase B: if the 4-in-1's onboard MCU owns that sensor's power rail,
this pin has no effect. In that case the whole board's supply would have to be
duty-cycled instead. Establish which while decoding the protocol.

---

## Bring-up order

Do not wire everything and hope.

1. Flash `env:nodemcuv2`, confirm the banner on USB serial at 115200.
2. Fit the dividers. Meter them with the sensors *unpowered* — confirm ≈3.3 V at
   the ESP pin for a 5 V input before connecting anything.
3. Wire the 4-in-1 alone. Flash `env:sniffer` and decode the protocol
   ([`ph-4in1-protocol.md`](ph-4in1-protocol.md)).
4. **Power the MAX485 alone, before the probe.** Meter RO: it should idle high at
   the 5 V rail, and ≈3.3 V after the divider at D7. Getting this wrong is what
   kills an ESP8266 pin, and it is much cheaper to find here than after the probe
   is in the ground. Meter D0 too: **LOW at rest**, or the pulldown is missing.
5. **Prove the transceiver with a loopback**, before involving the probe at all.
   Ground RE so the receiver stays on, drive DE, transmit any frame — you should
   receive your own bytes back. That single result splits the problem in half:
   an echo proves D1→DI, RO→D7, the divider, the 5 V supply, the ground and the
   chip; no echo means the fault is on the MCU side and the probe is irrelevant.
6. Wire the soil probe. **Watch A/B polarity** — reversed *power* destroys the
   device, though swapping A and B is safe and is a legitimate thing to try if it
   stays silent. Cross-check the register map with a USB-RS485 dongle and an
   independent Modbus poller before trusting our decode.
7. Only then run both together, and watch for CRC failures that appear only in the
   combined configuration — that points at the RX arbitration, not the wiring.

### If the probe never answers

The typed `modbus::Error` splits the diagnosis in three, and knowing which one
you have saves hours:

| Error | Meaning | Look at |
|---|---|---|
| **`too-short`** | **Nothing came back at all.** The request is not reaching the bus, or the probe is unpowered | DE not driven (step 5), grounds not common, A/B swapped, probe supply |
| **`modbus-exception`** | **The probe IS alive** and refused a well-formed request | Almost always the wrong register map. Wiring, power, baud and address are all fine |
| **`crc-mismatch`** | Bytes arrived but were corrupt | Baud rate, or line noise. The driver already resyncs past a leading echo, so this is genuinely the line |

The distinction that matters most: **a wrong register map produces an exception
frame, not silence.** If you are seeing `too-short`, the register addresses are
not your problem yet — something electrical is.

Silence with DE driven and grounds tied points at A/B polarity. Swapping them is
free and non-destructive; do that before anything more elaborate.
