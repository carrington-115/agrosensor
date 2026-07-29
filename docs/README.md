<!-- SPDX-License-Identifier: CC-BY-4.0 -->

# AgroSensor Documentation

Field-node firmware for the AgroSmart precision-agriculture system: a NodeMCU
ESP-12E reading a water sensor board and a soil probe, and publishing to the
AgroSmart backend.

## Start here

| If you want to… | Read |
|---|---|
| Wire the thing without destroying it | [`hardware/wiring.md`](hardware/wiring.md) |
| Understand the code layout | [`modules/README.md`](modules/README.md) |
| Know what the node publishes | [`integration/dashboard-contract.md`](integration/dashboard-contract.md) |
| Get trustworthy numbers out of it | [`hardware/calibration.md`](hardware/calibration.md) |
| Unblock the 4-in-1 board | [`hardware/ph-4in1-protocol.md`](hardware/ph-4in1-protocol.md) |

## Hardware

- [**4-in-1 water board**](hardware/ph-4in1-module.md) — pH, light, temperature,
  water level. TTL serial, **9600** baud, 5 V.
- [**7-in-1 soil probe**](hardware/npk-7in1-probe.md) — moisture, temperature, EC,
  pH, N, P, K. RS485 Modbus RTU, **4800** baud, 4.5–30 V.
- [**Wiring**](hardware/wiring.md) — pin map, level shifting, power, bring-up order.
- [**Calibration**](hardware/calibration.md) — pH buffers, temperature
  compensation, NPK coefficient workflow.
- [**4-in-1 protocol**](hardware/ph-4in1-protocol.md) — Phase B procedure and
  findings template.

## Firmware

- [**Modules**](modules/README.md) — decomposition, the pure-parser rule, per-module
  status, and how each module is broken down before coding.

## Integration

- [**Telemetry contract**](integration/dashboard-contract.md) — payload spec, field
  sources, and the mismatches with the existing dashboard.

---

## Three things to know before touching anything

**1. The ESP8266 is not 5 V tolerant.** Both sensor boards are 5 V. Every
sensor-TX → ESP-RX line needs a divider or level shifter, fitted *before* first
power-on. See [`wiring.md`](hardware/wiring.md).

**2. N, P and K are not measured.** The soil probe measures bulk conductivity and
back-calculates all three from it. Out of the factory they are one EC reading
wearing three scaling factors, and dry soil legitimately reports zero nitrogen.
Every reading carries `npkEstimated` for exactly this reason. See
[`npk-7in1-probe.md`](hardware/npk-7in1-probe.md).

**3. The 4-in-1's serial format is undocumented.** Its framing is handled and
tested; its field layout is provisional until Phase B. See
[`ph-4in1-protocol.md`](hardware/ph-4in1-protocol.md).

## Project status

| Phase | State |
|---|---|
| A — Toolchain | ✅ Arduino framework, both envs build clean |
| B — 4-in-1 protocol | ⬜ **Blocked on hardware.** Sniffer ready: `pio run -e sniffer -t upload` |
| C — Modbus soil probe | ✅ Implemented and tested; needs on-hardware cross-check |
| D — Calibration | ✅ Maths implemented and tested; LittleFS persistence pending |
| E — Integration | ✅ Both sensors sampled, payload built and logged |
| F — Network delivery | ⬜ WiFi, NTP, store-and-forward, HTTP POST, OTA |

109 host-side tests passing (`pio test -e native`).

## Documentation licence

Documentation in this directory is CC BY 4.0; the firmware is MIT. See
[`../LICENSE`](../LICENSE) and [`../LICENSE-docs`](../LICENSE-docs).
