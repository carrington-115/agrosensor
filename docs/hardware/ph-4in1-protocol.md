<!-- SPDX-License-Identifier: CC-BY-4.0 -->

# 4-in-1 Serial Protocol — Phase B findings

> **STATUS: FORMAT CONFIRMED ON HARDWARE.** One question remains open — the
> water-level power gate, see [Open questions](#open-questions).

## The format

The board free-runs, emitting one newline-terminated **labelled ASCII** line
roughly three times per second at **9600 8N1**:

```
PH:37.61, W: 0, L: 108, T:  28,
```

| Label | Channel | Observed | Notes |
|---|---|---|---|
| `PH` | water pH | `37.61` | **RAW, not a pH.** See below |
| `W` | water level | `0` | `0` with nothing in contact |
| `L` | light | `90`–`108` | relative, moves with ambient light |
| `T` | temperature | `28` | °C, integer, matched room temperature |

Numbers are space-padded to a fixed width, so the gap after a label varies with
magnitude — `L: 90` and `L: 108`. Every line carries a trailing comma. The parser
is whitespace- and separator-tolerant, so none of this needs special handling.

### ⚠ `PH` is a raw value, not a pH

The board reported `37.61` sitting in open air. That is not a pH — it is the
board's raw scale, and `calib::apply()` exists to map it onto 0–14 via a
two-point calibration.

**This caused a real bug.** `lib/Ph4in1` used to check the raw value against
0–14 and clear a `phPlausible` flag; `main.cpp` gated on that flag, so `phWater`
was **never published at all**. The range check now happens in `buildSnapshot()`
*after* calibration, where it means something. `test_ph4in1` has the captured
line as a regression, and `Ph4in1::Reading::ph` is documented as raw.

Until a two-point calibration is loaded and stored, `phWater` is correctly
absent from telemetry — an uncalibrated raw number is not a pH.

### What this settles

- **Labelled, not CSV.** `CsvLayout`'s guessed column order never applies to this
  board. The CSV path stays for a possible other revision, but it is not in use.
- **Free-running.** Nothing needs to be transmitted to it, so D6/TX is not
  load-bearing for this board.
- **`PH4IN1_SELF_COMPENSATES = 0` is right.** A board emitting an uncalibrated
  raw figure is not applying Nernst compensation to it, so the firmware's
  calibrate-then-compensate order stands.

### Open questions

- **Does `PIN_WATER_LEVEL_POWER` (D2) do anything?** `W: 0` is equally consistent
  with "the gate works and there is no water" and "the 4-in-1's onboard MCU owns
  that rail and D2 is inert". Settle it by wetting the level sensor and comparing
  `W` with D2 high versus low.

---

## Original procedure

Kept for the next undocumented board. The steps below are how the above was
established.

---

## Procedure

```
pio run -e sniffer -t upload
pio device monitor -e sniffer
```

The sniffer (`src/sniffer/sniffer.cpp`) dumps the raw stream as hex and ASCII side
by side and marks inter-byte gaps over 50 ms, which is usually the clearest
framing signal when there is no visible terminator.

### Step 1 — Characterise the stream

Answer in order, recording evidence rather than impressions:

- [ ] **Text or binary?** Printable ASCII in the right-hand column, or arbitrary
      bytes?
- [ ] **Where do frames end?** `\r`, `\n`, `\r\n`, a fixed length, or only a gap?
- [ ] **Labelled or positional?** `pH:7.02 T:24.8` versus `7.02,24.8,780,63`.
- [ ] **Free-running or request-response?** If nothing arrives unprompted, set
      `kProbeTx` in the sniffer and the D6/TX line becomes load-bearing.
- [ ] **How many values per frame**, and to how many decimal places?
- [ ] **Transmit period?**

If the output is garbage at 9600, set `kSweepBaud = true` before suspecting the
wiring — it cycles 9600 / 4800 / 19200 / 38400 / 57600 / 115200.

### Step 2 — Identify each channel

**Perturb one channel at a time and note which value moves.** There is no
shortcut: a pH value silently read out of the light column looks entirely
reasonable and would be entirely wrong.

| Action | Expected to move |
|---|---|
| Cover the LDR / shine a light on it | light |
| Dip the electrode in pH 4 buffer, then pH 7 | pH |
| Warm the temperature sensor | temperature |
| Bridge the level traces with a wet finger | water level |

### Step 3 — Determine the direction and scale of water level

Higher water should mean a higher value. Establish whether it reports raw ADC
counts, a percentage, or millimetres — and remember the output is non-linear by
design, so a linear map to depth will be wrong.

### Step 4 — Settle the compensation question

Hold pH constant and change the solution temperature. If the reported pH **does
not move**, the board compensates internally and `PH4IN1_SELF_COMPENSATES` in
`include/config.h` must be set to `1`. Compensating twice doubles the error
instead of cancelling it.

### Step 5 — Capture fixtures

Copy representative raw lines into `test/fixtures/`, including anything
malformed, truncated or noisy that you observe. Then add parser tests in
`test/test_ph4in1/`. Every real frame captured here is a permanent regression
test; see [`../../test/README`](../../test/README).

---

## Findings

*Fill in as you go. Delete the "not determined" banner above once complete.*

### Physical layer

| Property | Value |
|---|---|
| Baud rate | _confirmed / actual:_ |
| Frame format | 8N1? |
| Logic level measured at board TX | _V_ |
| Transmit period | _ms_ |
| Free-running or request-response | |
| Request bytes (if any) | |

### Message format

```
paste representative raw lines here, hex and ASCII
```

Terminator: _____
Field separator: _____
Labelled or positional: _____

### Channel map

| Position / label | Channel | Unit | Decimals | Observed range |
|---|---|---|---|---|
| | pH | | | |
| | temperature | | | |
| | light | | | |
| | water level | | | |

### Resolved unknowns

- [ ] `PH4IN1_SELF_COMPENSATES` set to ___ because ___
- [ ] Water level reports ___ (raw / % / mm), direction ___
- [ ] Light is ___ (raw counts / mapped), so the `sunlight` telemetry field means ___
- [ ] Water-level power gating on D2 does / does not take effect
- [ ] Supply current measured: ___ mA

### Code changes required once known

- [ ] Set `ph4in1::CsvLayout` in `src/main.cpp` — or delete it, if the board emits
      labels (the labelled path is order-independent and needs no configuration).
- [ ] Set `layout.expectedCount` so a column-count change is caught rather than
      silently misread.
- [ ] Add captured frames to `test/fixtures/` and tests to `test/test_ph4in1/`.
- [ ] Update the alias table in `lib/Ph4in1/Ph4in1.cpp` if the board uses labels
      not already covered.
