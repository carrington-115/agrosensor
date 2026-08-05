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
| Soil probe RX (← converter TXD) | D7 | 13 | 4800 baud, **via divider** |
| Soil probe TX (→ converter RXD) | D1 | 5 | 3.3 V direct, no divider |
| Water-level power gate | D2 | 4 | drives the trace sensor's supply |
| Debug + flashing | — | 1/3 | UART0 on USB, 115200 |

### Why these pins

Both sensors are ≤9600 baud, which `SoftwareSerial` handles comfortably. Using it
for both means **UART0 stays on USB for logging the whole way through** — no
`Serial.swap()`, no external USB-TTL adapter, and no boot-strap-pin risk.

Constraints the map respects:

- **GPIO16 (D0) has no interrupt support**, so it can never be a `SoftwareSerial`
  RX pin.
- **Boot-strap pins**: GPIO0 (D3) and GPIO2 (D4) must be HIGH at boot; GPIO15 (D8)
  must be LOW. All three are avoided.
- **No DE/RE pin** is needed: the RS485 converter is an **auto-flow-control
  module** — VCC/GND/TXD/RXD only — which senses the TX line and flips the bus
  itself. That removes the classic Modbus bug where flipping direction before the
  last byte clears the shift register truncates the request, and it spends no
  GPIO, which matters here because every other usable pin is taken.

  This replaced an **HW-097** (bare MAX485 breakout: 5 V-only, DE/RE brought
  out), which was tried and rejected. Substituting any bare MAX485 brings the
  direction problem back into `soil::Port::poll()` — prefer a **MAX3485**
  (3.3 V native) if you ever must.

### The one hard rule in software

Two `SoftwareSerial` instances **cannot reliably receive at the same time**.
`main.cpp` enforces this with `listenTo()`, which enables RX on exactly one port.
Sampling is strictly sequential: drain the 4-in-1, hand RX to the probe, run one
Modbus transaction, hand it back. Breaking that discipline produces intermittent
CRC failures that look like a wiring fault.

---

## Baud rates differ

| Device | Baud |
|---|---|
| 4-in-1 water board | **9600** |
| 7-in-1 soil probe | **4800** |

Getting these the wrong way round is the single most common cause of a sensor that
appears dead. The symptom to look for: `[framing]` logging a climbing
`discarded` count with `lines=0`.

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
4. **Power the RS485 converter alone, before the probe.** Meter its TXD: it
   should idle high at the 5 V rail, and ≈3.3 V after the divider at D7. Getting
   this wrong is what kills an ESP8266 pin, and it is much cheaper to find here
   than after the probe is in the ground.
5. Wire the soil probe alone. **Watch A/B polarity** — reversed wiring can
   destroy it. Cross-check the register map with a USB-RS485 dongle and an
   independent Modbus poller before trusting our decode.
6. Only then run both together, and watch for CRC failures that appear only in the
   combined configuration — that points at the RX arbitration, not the wiring.

### If the probe never answers

The typed `modbus::Error` narrows it fast:

- `TooShort` (nothing came back) — baud (4800, **not** 9600), slave address, A/B
  swapped, or the converter is not transmitting at all. On an auto-flow-control
  module the first suspect is its **RXD input**: it takes 3.3 V from D1 directly,
  and if that does not clear the module's threshold it never keys the bus.
- `CrcMismatch` (bytes came back, wrong) — bus noise, or a converter that echoes
  the request back on its own RX. The driver resyncs past a leading echo
  (`modbus::findResponse`), so a persistent mismatch here is genuinely the line.
