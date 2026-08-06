<!-- SPDX-License-Identifier: CC-BY-4.0 -->

# Roadmap and completion audit

What is actually built, what is not, and what the gaps cost. The phase tables in
[`../README.md`](../README.md) and [`README.md`](README.md) give the summary; this
file is the detail behind them.

A phase marked ✅ means *the code exists and its decisions are covered by host
tests*. It does not mean the behaviour has been confirmed against real hardware —
that distinction is tracked separately below, and it matters, because every
register offset and scaling factor in this firmware currently comes from a vendor
manual rather than from a measurement.

---

## Phase status

| Phase | State |
|---|---|
| A — Toolchain | ✅ Both envs build clean, no warnings |
| B — 4-in-1 protocol | ⬜ **Blocked on hardware.** Framing is done and tested; the field layout is a guess |
| C — Modbus soil probe | 🟡 Read path implemented, tested, echo-tolerant. **Write path (coefficients) and on-hardware cross-check outstanding** |
| D — Calibration | 🟡 pH maths and EC→nutrient fit implemented and tested; persistence via LittleFS implemented. **No on-node way to enter calibration points** |
| E — Integration | ✅ Both sensors sampled, snapshot built, payload serialised |
| F — Network delivery | 🟡 WiFi, NTP, HTTP uplink and store-and-forward implemented against a mock. **TLS and OTA outstanding; the real backend does not exist** |

---

## Soil probe / NPK

### Closed

| Item | Where |
|---|---|
| Register decode, engineering units, both vendor bugs | `lib/SoilProbe/SoilProbe.cpp`, `test/test_soilprobe` |
| Echo-tolerant frame resync — **load-bearing**, since RE is grounded and the receiver hears our own request | `modbus::findResponse`, `test/test_modbus` |
| RS485 bus direction control (bare MAX485), with a computed turnaround guard | `PIN_SOIL_DE_RE`, `soil::Port::receiveMode()`, `modbus::characterTimeUs()` |
| Baud rate corrected 4800 → **9600**, confirmed on hardware against a manual that says 4800 | `soil::kBaud` |
| Modbus function `0x10` writes + IEEE-754 register packing | `lib/ModbusFrame`, `test/test_modbus` |
| EC→nutrient least-squares fit | `calib::fitNutrient`, `test/test_calibration` |
| Calibration persistence across reflash | `lib/Calibration/CalibrationStore.*` |
| `npkEstimated` derived from whether a fit is loaded, not hardcoded | `src/main.cpp` |

### Open

| # | Gap | Cost |
|---|---|---|
| S1 | **The register map is very likely wrong.** The probe answers and the CRC verifies, but the values do not look like measurements: `moisture 0, temp 0, EC 1000, pH 0, N 0, P 0, K 0`. Temperature reads 0.0 °C while the 4-in-1 in the same room reads 28 °C, and EC 1000 with all-zero N/P/K is self-contradictory since the probe derives NPK *from* EC | **Highest-value outstanding work.** Sweep candidate blocks (`0x0000`, `0x0006`, `0x0012`, `0x001E`) while warming and wetting the probe, and see which registers actually move. A reference implementation for the same class of probe reads N/P/K at `0x001E`–`0x0020`, so at least two maps exist in the wild. Until this is settled, nothing about the decode is verified |
| S2 | **No on-node calibration entry.** `fitNutrient` and `fitTwoPoint` exist and are tested, but nothing on the device can feed them lab pairs or buffer readings — they can only be driven from a host | Calibration is implementable but not yet *operable* in the field |
| S3 | **No slave-address configuration.** `kDefaultAddress` is fixed at `0x01` | Fine for one probe; blocks ever bussing several |
| S4 | Salinity/TDS registers `0x0007`/`0x0008` unread | Deliberate — the manual marks them "reference only", and salinity is derived from EC instead. Recorded so it is not mistaken for an oversight |

---

## Networking

### Closed

| Item | Where |
|---|---|
| WiFi provisioning via captive portal, with a timeout so an unprovisioned node still samples | `lib/Net/WifiLink.*` |
| SNTP time sync; `ts` omitted until the clock is plausible | `lib/Net/TimeSync.*` |
| HTTP POST with per-device token, typed failure classification | `lib/Net/HttpUplink.*`, `net::classifyStatus` |
| Exponential backoff | `lib/Net/Backoff.*`, `test/test_net` |
| LittleFS store-and-forward, overwrite-oldest, replay with original `ts` | `lib/Queue/*`, `test/test_queue` |
| `diag.rssi` populated | `src/main.cpp` |
| Local mock endpoint to develop against | `tools/mock-ingest.py` |

### Open

| # | Gap | Cost |
|---|---|---|
| N1 | **No TLS.** Plain HTTP by design for now — BearSSL costs ~16–22 KB of heap per handshake on top of WiFi | The device token crosses the network in clear. Acceptable on a lab LAN, **not** acceptable in the field |
| N2 | **No OTA.** Every firmware change needs physical access | Painful once nodes are deployed; cheap to add before they are |
| N3 | **The ingest endpoint does not exist.** `app/agro-app-backend/` is empty, there are no `app/api/` routes, no DB schema and no migrations | End-to-end is only verified against `tools/mock-ingest.py`. The contract in [`integration/dashboard-contract.md`](integration/dashboard-contract.md) is still a proposal, not an agreement |
| N4 | **`sensorId` is a compile-time constant.** One firmware image cannot serve two nodes | Blocks any deployment past the first device |
| N5 | **No RLS story.** The dashboard's Supabase project has no row-level-security policies and no ownership column | Recorded in the contract doc; it is a backend decision, but the device half (per-device token) is built assuming it gets made |

---

## Phase B — format confirmed

The 4-in-1's wire format was established on hardware:
`PH:37.61, W: 0, L: 108, T:  28,` — labelled ASCII, free-running at ~3 Hz, 9600
8N1. Full findings in [`hardware/ph-4in1-protocol.md`](hardware/ph-4in1-protocol.md).

**Settled:**

- **Labelled, not CSV.** `CsvLayout`'s guessed column order never applies to this
  board. The CSV path stays for a possible other revision.
- **`PH` is a RAW value, not a pH** (37.61 in air). This exposed a real defect:
  the parser checked the raw value against 0–14 and `main.cpp` gated on the
  result, so `phWater` was never published. The range check now runs after
  `calib::apply()`.
- **`PH4IN1_SELF_COMPENSATES = 0` is correct.** A board emitting an uncalibrated
  raw figure is not applying Nernst compensation to it.

**Still open:**

- **Does `PIN_WATER_LEVEL_POWER` (D2) do anything?** `W: 0` is equally consistent
  with a working gate and no water, or an inert pin because the board's MCU owns
  that rail. Wet the sensor and compare `W` with D2 high versus low.
- **Water pH stays absent from telemetry until a two-point calibration is stored**
  — correct, since a raw 37.61 is not a pH, but it means `phWater` is not yet
  usable end to end.

---

## Cross-cutting

| # | Item | Note |
|---|---|---|
| X1 | **Footprint after Phase F: RAM 40.9%, Flash 38.8%** (was 37.1% / 26.9% before WiFi, HTTPClient and LittleFS) | Flash is comfortable. Watch *free heap* at runtime — `[diag]` logs it every cycle — because TLS will eventually want ~16–22 KB of headroom on top |
| X2 | `test/fixtures/` is documented in `test/README` but does not exist | Soil frames are constructed in-test instead. Either add the fixtures or correct the README |
| X3 | `docs/modules/SoilProbe.md`, `ModbusFrame.md`, `Calibration.md`, `Ph4in1.md` are referenced from module headers but do not exist | `docs/modules/README.md` covers the same ground; either write them or repoint the references |
| X4 | `.github/workflows/code-review.yml` runs with `--max-turns 25`, which a large PR exhausts before the agent posts its findings | The check then fails with `error_max_turns` — a budget exhaustion, not a defect. Raise the ceiling or split large changes across PRs |
| X5 | `EspSoftwareSerial` is LGPL-2.1+ and statically linked | `THIRD-PARTY.md` has the checklist; it is unmet for distributing prebuilt binaries |
