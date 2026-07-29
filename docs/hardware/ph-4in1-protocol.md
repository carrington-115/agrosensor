<!-- SPDX-License-Identifier: CC-BY-4.0 -->

# 4-in-1 Serial Protocol — Phase B findings

> **STATUS: NOT YET DETERMINED.**
>
> This document is a template. The vendor does not document the 4-in-1 board's
> serial output format, and it cannot be inferred from the datasheet. Until it is
> filled in, `lib/Ph4in1`'s field parser is provisional and its CSV column order
> is **a guess**.
>
> Everything downstream of this — trustworthy `phWater`, `sunlight` and
> `waterLevel` values in telemetry — is blocked on it.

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
