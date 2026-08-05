<!-- SPDX-License-Identifier: CC-BY-4.0 -->

# Firmware Modules

How the firmware is decomposed, why it is decomposed that way, and how each module
is broken down further before any code gets written.

---

## The shape

```
src/main.cpp              composition root — wiring and scheduling only
src/sniffer/sniffer.cpp   Phase B protocol sniffer (separate env, throwaway)

include/config.h          pins, intervals, identity (committed)
include/secrets.h         credentials (gitignored; template committed)

lib/ModbusFrame/          CRC-16, frame build/verify        pure
lib/SoilProbe/            Modbus decode + thin I/O          pure + guarded
lib/Ph4in1/               line framing + field parse        pure + guarded
lib/Calibration/          pH fit, Nernst compensation       pure
lib/Telemetry/            JSON payload construction         pure

test/                     host-side Unity tests
```

## The one rule everything else follows

**Parsers take a byte buffer, never a serial port.**

Every module with logic in it is a pure function over bytes or numbers. The only
code that touches hardware is a thin I/O wrapper with no branching in it, wrapped
in `#if defined(ARDUINO)` so it compiles to nothing on the host.

That is not architectural taste; it is the reason `pio test -e native` can exist.
Protocol decoding is where this firmware is most likely to be wrong, and where
being wrong is most dangerous — a mis-decoded register still looks like a
plausible number. It is also the single most painful thing to debug on-target,
where your instrumentation is a serial port you may have handed to a sensor.

Making decoding pure means every interesting case — a negative temperature, dry
soil, a corrupt CRC, a line split across two reads — is reproducible on your laptop
in milliseconds, from a fixture, forever.

### Corollaries

- **No module includes another module's header**, except `SoilProbe` →
  `ModbusFrame` (a genuine layering dependency: Modbus framing is beneath the
  probe, not beside it). Headers *within* a module — `HttpUplink` → `NetTypes`,
  `SpoolStore` → `RingIndex` — are not cross-module includes.
- **The transport is behind an interface.** `main.cpp` holds a `net::Uplink&`
  and never names HTTP, so swapping in TLS or MQTT later is a sibling class and
  one changed line rather than surgery on the sampling loop.
- **No global state.** Ports are constructed in `main.cpp` and passed in.
- **`Telemetry` does not know about the drivers.** It takes a neutral `Snapshot`
  struct. The mapping from `soil::Reading` and `ph4in1::Reading` onto it lives
  visibly in `main.cpp`, which is where hardware semantics meet the wire contract
  and therefore where it should be easy to find and change.
- **Failure is a typed enum, never a magic value.** `modbus::Error`,
  `ph4in1::ParseError`. "No reading" and "wrong reading" have completely different
  diagnostics, and `-1` hides both.
- **Drivers take `Stream&`**, not a concrete `SoftwareSerial`. The wiring decision
  stays in `main.cpp`, and a `HardwareSerial` can be substituted on the bench.

---

## How each module decomposes further

Every module follows this order. It is deliberately not "write the code, then test
it" — the sequence exists so the interface is decided while it is still cheap to
change, and so the tests describe intent rather than re-describing the
implementation.

1. **Interface first.** Write the header: the public functions, the result struct,
   and the error enum. Decide what failure looks like before deciding what success
   looks like. If the header needs a paragraph of prose to explain a field, write
   that paragraph — it is the spec.

2. **Fixtures second.** Collect the byte sequences the module must handle. Real
   captures where possible, hand-written where not, and always including the ugly
   cases: truncated, corrupt, empty, boundary values, and whatever the vendor's
   own code gets wrong.

3. **Tests third, failing.** Write them against the header, before the
   implementation exists. Each test name states a requirement
   (`test_dry_soil_zero_npk_is_valid_not_a_fault`), not a mechanism
   (`test_decode_2`).

4. **Implementation last**, until the tests pass. Nothing more.

5. **Integrate.** Only now does `main.cpp` learn the module exists.

Build order follows dependency, not enthusiasm:

```
ModbusFrame → SoilProbe → Calibration → Telemetry → Ph4in1 → (ReadingStore) → (Diagnostics)
```

No module should be more than a sitting's work. If one is, it is two modules.

---

## Module status

| Module | Status | Notes |
|---|---|---|
| `ModbusFrame` | **Complete** | CRC anchored on the vendor's documented frame; read `0x03`, write `0x10`, echo resync |
| `SoilProbe` | **Complete** | Both vendor bugs fixed with named regression tests; tolerant of a converter that echoes |
| `Calibration` | **Complete** | pH fit, EC→nutrient fit, and LittleFS persistence |
| `Telemetry` (payload) | **Complete** | Neutral `Snapshot`; knows nothing about the drivers |
| `Ph4in1` — `LineAssembler` | **Complete** | Format-independent, survives Phase B |
| `Ph4in1` — field parser | **Provisional** | CSV column order is a **guess** until Phase B |
| `Net` — `NetTypes`, `Backoff` | **Complete** | Failure classification and retry policy, pure |
| `Net` — `Uplink` | **Complete** | The interface `main.cpp` holds; transport is replaceable |
| `Net` — `HttpUplink` | **Complete** | Plain HTTP. **TLS outstanding** — see `docs/ROADMAP.md` N1 |
| `Net` — `WifiLink`, `TimeSync` | **Complete** | Portal with a timeout; `ts` omitted until the clock is plausible |
| `Queue` — `RingIndex` | **Complete** | Overwrite-oldest ring, pure, survives reboot via `restore()` |
| `Queue` — `SpoolStore` | **Complete** | LittleFS records at fixed offsets |
| OTA | **Not started** | `docs/ROADMAP.md` N2 |

Run `pio test -e native`. Every module with a decision in it has a suite;
see `test/README` for what is deliberately *not* tested and why.

---

## Per-module notes

### `ModbusFrame`

The foundation. `crc16`, `buildReadRequest`, `verifyResponse`, plus big-endian
register extraction including the signed variant.

The anchor test is worth calling out: the probe's manual documents the complete
request frame `01 03 00 00 00 07 04 08`, so the CRC of the first six bytes must be
`0x0804`, transmitted low byte first. That one assertion pins down both the
polynomial and the byte order, which is why every other test can safely build
frames using `crc16()` itself.

`verifyResponse` checks in a specific order, and the order is load-bearing: an
exception response is only 5 bytes, so if length were checked first, a well-formed
rejection would be reported as a confusing `LengthMismatch` instead of
`Exception`.

### `SoilProbe`

Decodes the 7-register response into engineering units. Two vendor bugs are fixed
here and both have named regression tests:

- **Signed temperature.** The vendor's samples read it unsigned, so `0xFF9B`
  (−10.1 °C) becomes ~6549 °C.
- **CRC verification.** The vendor's Arduino sample skips it entirely.

Also encodes three domain facts that are easy to get wrong:
`npkEstimated` (N/P/K are derived from EC, not measured), `likelyDry` (zero EC
zeroes NPK — expected, not a fault), and `phInRange` (the device only measures
pH 3–9).

### `Ph4in1`

Split by confidence level, which is the interesting design decision here.

`LineAssembler` handles framing and is format-independent, so it is complete and
permanent. It reassembles lines byte-by-byte because serial data arrives in
arbitrary chunks; it drops overlong lines whole rather than truncating them,
because a partial reading that parses is worse than no reading; and it counts
discarded bytes, which makes a baud mismatch visible instead of mysterious.

The field parser handles both shapes these boards use. The labelled path is
order-independent and should survive Phase B untouched. The CSV path **cannot know
which column is which**, so its column order is a caller-supplied `CsvLayout` whose
defaults are explicitly a guess.

### `Calibration`

Pure maths: two-point pH fit, and Nernst temperature compensation pivoting on the
isopotential point at pH 7. Degenerate inputs are refused rather than allowed to
divide by near-zero, and an invalid fit passes values through unchanged so a bad
calibration degrades to uncalibrated rather than to garbage.

### `Telemetry`

Builds the payload with `snprintf` rather than a JSON library. For a fixed-shape
document that removes a dependency, a licence to audit, and per-publish heap churn
on a chip where heap is the scarcest resource. The tradeoff would flip if the
schema became dynamic.

Absent fields are **omitted, not zeroed** — an unplugged board must not report
pH 0.0. The test that matters most is the empty-snapshot case, which pins down
`"readings":{}` with no stray comma; hand-rolled JSON almost always breaks there
first.

---

## Scheduling discipline in `main.cpp`

- **No `delay()` in the main path.** The ESP8266 must return to the SDK regularly
  to service WiFi, or it watchdog-resets. Waits are `millis()`-scheduled with
  `yield()`.
- **Rollover-safe comparisons.** `(int32_t)(now - deadline) >= 0`, not
  `now >= deadline`, so the scheduler survives the ~49-day `millis()` wrap.
- **Sequential sampling, enforced.** Two `SoftwareSerial` instances cannot reliably
  receive simultaneously. `listenTo()` enables RX on exactly one port. Breaking
  this produces intermittent CRC failures that look convincingly like a wiring
  fault.
