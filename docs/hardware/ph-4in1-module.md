<!-- SPDX-License-Identifier: CC-BY-4.0 -->

# 4-in-1 pH / Light / Temperature / Water-Level Board

Vendor: Sensor Embedded (via IndiaMART). Sold as a "pH Sensor PCB".

**Interface:** TTL UART, 9600 baud, 8N1, 5V supply.
The [soil probe](npk-7in1-probe.md) also runs at **9600** — its manual says 4800,
but the device in hand answers only at 9600.

---

## Reading this document

The analysis below was produced by research against the vendor datasheet and the
component families these boards are built from. It is genuinely useful, but the
datasheet is thin and much of the detail is **reconstructed rather than
specified**. Treating inference as fact is how you end up debugging the wrong
thing for a day, so the three tiers are separated explicitly.

### Confirmed — stated by the datasheet

- 5V supply and ground.
- TTL serial output, **9600 baud**.
- Serial lines are **crossed**: sensor TX → your RX, sensor RX → your TX.
- Four channels: pH, light intensity, temperature, water level.
- The datasheet also refers to digital pins D5/D6/D7 as sensor outputs.

### Inferred — consistent with how these boards are built, not documented

- **An onboard microcontroller** (ATmega/Arduino-class) reads all four raw
  sensors, does the ADC conversion and maths, and streams results as text. The
  giveaway is the datasheet contradiction: it describes a 9600-baud UART *and*
  lists "D5/D6/D7" outputs, which is Arduino pin naming. Consequence: you read
  pre-processed values, not electrode millivolts.
- **pH front end** is a glass combination electrode on a BNC connector feeding a
  PH-4502C-family conditioning board, which outputs 0–5V with pH 7 ≈ 2.5V. On
  this integrated module that conditioned voltage goes to the onboard MCU's ADC
  rather than to you.
- **Water level** is the interleaved-trace type, with ten alternating copper
  traces and an S8050 NPN transistor acting as a switch.
- **Temperature** is a thermistor or a digital IC such as a DS18B20.

### Unknown — to be established in Phase B

None of this is documented, and all of it is needed:

- The **serial message format**. Text or binary; line-terminated or fixed-length;
  labelled fields or positional CSV.
- **Per-channel units and resolution**, and what water level actually reports —
  raw ADC counts, a percentage, or millimetres.
- **Field order**, if the format turns out to be positional.
- **Free-running or request-response.** If the latter, the TX line to the board
  becomes load-bearing.
- Whether the board **already temperature-compensates its own pH output**. This
  one matters a lot: if it does and we compensate again, the error doubles
  instead of cancelling. Tracked as `PH4IN1_SELF_COMPENSATES` in
  `include/config.h`.
- Supply current, probe range and lifespan, operating temperature limits.

Procedure and findings: [`ph-4in1-protocol.md`](ph-4in1-protocol.md).
Tooling: `pio run -e sniffer -t upload`.

---

## Original analysis

*Preserved as written. Read it alongside the tiering above.*

### What the module actually is

Despite the name "pH Sensor PCB," it's a **four-in-one water/environment
monitoring board**: pH, light intensity (LDR), temperature, and water level, all
on one PCB reporting over a serial link. It's aimed at hobby/student projects in
hydroponics, aquaponics, and water-quality monitoring rather than lab-grade
instrumentation.

The key architectural clue is the datasheet contradiction: it tells you to wire
TX/RX for TTL serial at 9600 baud, *and* it lists digital pins D5/D6/D7 as sensor
outputs. Those "D5/D6/D7" labels are Arduino pin naming. That tells you the board
has an **onboard microcontroller** (an ATmega/Arduino-class chip) that reads all
four raw sensors, does the analog-to-digital conversion and math, and then
streams the results as text over the UART. So you don't interface with the raw
electrode yourself — you read pre-processed values off the serial port. This is
different from a bare pH board where you'd read millivolts on your own ADC.

### The pH sensor (the heart of it)

The pH element is almost certainly a standard **glass combination electrode on a
BNC connector**, feeding a signal-conditioning board of the PH-4502C family. The
electrochemistry is what matters:

A pH glass electrode has a thin glass membrane; when dipped in solution, hydrogen
ions exchange at the membrane surface and generate a tiny voltage between the
sensing and reference electrodes. This membrane is filled with a buffer solution
of known pH (typically pH = 7), which sets a stable internal reference so the
measured potential depends on the *external* solution.

That voltage follows the **Nernst relationship**: at 25 °C, pH 7 (neutral)
produces ~0 mV, and every pH unit away from 7 shifts the output by about
**±59.16 mV** — positive as it gets acidic, negative as it gets alkaline. At pH 7
the electrode potential is zero; at pH 4 it goes positive; at pH 10 it goes
negative. The full range spans roughly −400 mV to +400 mV across the 0–14 scale.

Because that raw signal is tiny and high-impedance, the board conditions it: the
PH-4502C accepts a BNC glass electrode and outputs a 0–5V analog voltage
proportional to measured pH, typically scaling things so pH 7 corresponds to
2.5 V at the output. On this integrated module, that conditioned voltage then
goes into the onboard MCU's ADC rather than to you directly.

Two practical realities of glass electrodes:

- **They drift and must be calibrated** against known buffer solutions (pH 4.0,
  7.0, 10.0). The recommended calibration period is roughly every six months,
  more often for dirty solutions.
- **They must be stored wet** — the tip is kept in KCl storage solution or pH 4
  buffer, never dry, or the membrane degrades.

Temperature also affects the reading (the 59.16 mV slope itself is
temperature-dependent), which is part of why the module bundles a temperature
sensor.

### The other three sensors

**Light intensity (LDR):** A light-dependent resistor — a photoresistor whose
resistance falls as light increases. Wired in a voltage divider, it gives an
analog voltage that tracks brightness. It's qualitative (relative light level),
not a calibrated lux meter.

**Temperature:** Almost certainly a thermistor or a digital temp IC (e.g.
DS18B20). Beyond being a listed feature, its real job is to let you
**temperature-compensate the pH reading**, since pH accuracy degrades if you
ignore solution temperature.

**Water level:** This is the interleaved-trace type. Exposed copper traces form a
variable resistor whose resistance changes with water contact — one set of traces
connects to power through a resistor, the other to a transistor base. The sensing
part is ten copper traces in an alternating pattern, with an S8050 NPN transistor
acting as a switch; as water bridges more traces, more current flows and output
voltage rises. So **higher water = higher voltage**, roughly proportional to
submerged depth.

Worth knowing about this water-level design — it has real limitations: accuracy
suffers from electrolysis, the output is non-linear so mapping to actual depth
needs a formula, and water clinging to the PCB can cause false readings — it's
best for detecting presence rather than precise level. Constant power also
corrodes the traces, so it's best to power it only when taking a reading.

### Wiring and communication

From the datasheet: 5 V and GND power the board; you cross the serial lines
(**sensor TX → your RX, sensor RX → your TX**) and read at **9600 baud**. On the
serial stream you get the pH, light, and temperature values (the D5/D6/D7
references). Any 3.3 V microcontroller (ESP32, etc.) should use a level shifter
or verify the logic level, since the board is specced at 5 V.

### Honest assessment and gaps

This is a **teaching/prototyping module**, not a precision instrument. Expect
roughly ±0.1–0.3 pH after good calibration, uncalibrated light and level
readings, and a probe that needs regular buffer calibration and wet storage. The
datasheet omits everything that would matter for serious use: exact serial
message format, the resolution/units of each channel, supply current, probe
range/lifespan, and operating temperature limits.

The single most useful thing to nail down before building anything is the
**serial output format** — the exact string the board sends at 9600 baud
(comma-separated values? labelled fields? what units?). That's not documented, so
you'd want to connect it to a serial monitor and observe the raw output first.

---

## How this shaped the firmware

| Finding | Consequence in code |
|---|---|
| Format undocumented | `lib/Ph4in1` split into format-independent `LineAssembler` (done, tested) and a provisional field parser (gated on Phase B) |
| Board is 5V, ESP8266 is not 5V tolerant | Divider required on its TX line — [`wiring.md`](wiring.md) |
| Level traces corrode under constant bias | Powered from `PIN_WATER_LEVEL_POWER`, energised only around a sample |
| LDR is qualitative, not lux | Published as `sunlight` but documented as relative; never presented as a calibrated unit |
| Water level is non-linear | Treated as coarse band / presence, not depth |
| Electrode drifts, needs buffers | `lib/Calibration` two-point fit — [`calibration.md`](calibration.md) |
| Slope is temperature-dependent | `calib::compensate()`, pivoting on pH 7 |
| Might self-compensate | `PH4IN1_SELF_COMPENSATES` flag, defaults to 0, resolve in Phase B |

## Handling

- **Store the electrode wet** — KCl storage solution or pH 4 buffer, never dry.
- Recalibrate roughly every six months, more often in dirty water.
