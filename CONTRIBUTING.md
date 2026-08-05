<!-- SPDX-License-Identifier: CC-BY-4.0 -->

# Contributing to AgroSensor

## Setup

```bash
pio pkg install
pio test -e native        # 194 tests, ~20s, no board required
pio run -e nodemcuv2      # build firmware
```

Optional, only needed for Phase F networking:

```bash
cp include/secrets.example.h include/secrets.h
```

## Before opening a pull request

- [ ] `pio test -e native` passes
- [ ] `pio run -e nodemcuv2` and `pio run -e sniffer` build **warning-free**
      (`-Wall -Wextra` is on; treat warnings as errors even though the build
      doesn't)
- [ ] New logic has host-side tests
- [ ] SPDX header on new files (`// SPDX-License-Identifier: MIT` for source,
      `<!-- SPDX-License-Identifier: CC-BY-4.0 -->` for docs)
- [ ] Docs updated if behaviour or wiring changed

---

## The architectural rule

**Parsers take a byte buffer, never a serial port.**

Anything with logic in it must be a pure function over bytes or numbers, in a
`lib/` module. Hardware I/O goes in a separate thin wrapper guarded by
`#if defined(ARDUINO)`, containing no branching.

This is the constraint that makes host-side testing possible, and it is not
negotiable in review. Protocol decoding is both the most likely thing to be wrong
and the most painful thing to debug on-target, where your instrumentation is a
serial port you may have handed to a sensor.

If a pull request puts a calculation in `main.cpp` or reaches for a `Stream` inside
a decoder, that is the thing review will ask you to change.

## Module conventions

- No cross-module includes, except `SoilProbe` → `ModbusFrame` (real layering).
- No global state; ports are constructed in `main.cpp` and passed in.
- Drivers take `Stream&`, not a concrete `SoftwareSerial`.
- Failure is a typed enum, never a magic value. "No reading" and "wrong reading"
  need different diagnostics.
- **Absent data is absent, never zero.** A missing pH must not surface as `0.0` —
  that is a plausible acid reading nobody downstream could distinguish from a real
  one.

Full rationale: [`docs/modules/README.md`](docs/modules/README.md), [`lib/README`](lib/README).

## Adding a module

In this order, and the order is the point:

1. **Interface** — header, result struct, error enum. Decide what failure looks like
   before what success looks like.
2. **Fixtures** — the byte sequences it must handle, including truncated, corrupt,
   empty and boundary cases.
3. **Tests, failing** — written against the header, before the implementation.
4. **Implementation** — until they pass. Nothing more.
5. **Integrate** — only now does `main.cpp` learn it exists.

If a module is more than a sitting's work, it is two modules.

## Test conventions

Test names state a requirement, not a mechanism:

```
✓ test_dry_soil_zero_npk_is_valid_not_a_fault
✗ test_decode_2
```

**When you fix a hardware bug, add the frame that triggered it to
`test/fixtures/` and write a regression test.** That is the difference between
fixing a bug and fixing it permanently. Mark vendor-bug regressions with a comment
saying so, as the existing ones do — a future reader needs to know why an
apparently trivial assertion is load-bearing.

---

## Working on hardware

**Never skip the level shifting.** The ESP8266 is not 5 V tolerant (3.6 V absolute
max) and both sensor boards are 5 V. Meter your dividers with the sensors
unpowered before connecting anything. See
[`docs/hardware/wiring.md`](docs/hardware/wiring.md).

Bring sensors up **one at a time**. If CRC failures appear only when both are
connected, suspect the `SoftwareSerial` RX arbitration in `main.cpp`, not the
wiring — two instances cannot reliably receive simultaneously.

### Phase B is the open task

The 4-in-1 board's serial format is undocumented and blocks trustworthy `phWater`,
`sunlight` and `waterLevel` values. If you have the hardware, this is the highest-value
contribution available:

```bash
pio run -e sniffer -t upload && pio device monitor -e sniffer
```

Procedure and a findings template:
[`docs/hardware/ph-4in1-protocol.md`](docs/hardware/ph-4in1-protocol.md). Please
include captured raw frames in the pull request.

## Domain facts worth knowing before you "fix" them

Two behaviours look like bugs and are not:

- **Dry soil reports zero nitrogen.** No moisture → no ion conduction → EC ≈ 0 →
  the EC-derived NPK collapses to zero. There is a test asserting this decodes as
  *valid*. Do not "fix" it into a fault.
- **`npkEstimated` is always `true`.** The probe derives N/P/K from conductivity
  rather than measuring them. It flips to `false` only after per-soil coefficients
  are written to the device.

[`docs/hardware/npk-7in1-probe.md`](docs/hardware/npk-7in1-probe.md) explains both.

## Reporting a hardware bug

Include: board revision, exact sensor model, wiring (especially your divider
values), the raw frame if you have one, and the `[framing]` counters from the
serial log. A climbing `discarded` count with `lines=0` almost always means a baud
mismatch rather than a code fault.

## Licensing your contribution

Contributions are accepted under the project's licences: MIT for source, CC BY 4.0
for documentation. Note that the firmware links LGPL-2.1+ components — see
[`THIRD-PARTY.md`](THIRD-PARTY.md) before adding dependencies, and check the
licence of anything new.
