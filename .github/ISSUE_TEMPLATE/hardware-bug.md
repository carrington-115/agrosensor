---
name: Hardware bug
about: A sensor reads wrong, reads nothing, or the node misbehaves on real hardware
title: '[HW] '
labels: hardware
---

## What happened

<!-- Expected vs actual. Include real numbers. -->

## Setup

- **Board revision:** <!-- NodeMCU ESP-12E, or other -->
- **Sensor model:** <!-- 4-in-1 water board / 7-in-1 soil probe / both -->
- **Firmware version:** <!-- AGRO_FIRMWARE_VERSION, or commit SHA -->
- **PlatformIO core:** <!-- pio --version -->

## Wiring

- **Divider values on sensor-TX → ESP-RX lines:** <!-- e.g. 1k + 2k -->
- **Measured voltage at the ESP RX pin:** <!-- V -->
- **Supply:** <!-- USB / VIN / separate 5V / 12V -->
- **Any deviation from docs/hardware/wiring.md:**

> The ESP8266 is not 5 V tolerant. Please confirm you have dividers or a level
> shifter fitted before reporting a sensor that reads garbage — it is by far the
> most common cause.

## Serial log

<!-- Paste output from `pio device monitor`, including the [framing] lines. -->

```
```

**`[framing]` counters:** lines=___ discarded=___ overflows=___

> A climbing `discarded` count with `lines=0` almost always means a baud mismatch,
> not a code fault. Both run at 9600 — note the soil probe's manual says 4800,
> but the device in hand does not.

## Raw frame, if you have one

<!-- Hex bytes from `pio run -e sniffer`. This is the single most useful thing
     you can attach — it becomes a permanent regression test. -->

```
```

## Checked against known non-bugs

<!-- Two behaviours look like bugs and are not. Please rule these out first. -->

- [ ] Zero nitrogen — is the soil **dry**? No moisture means no conduction means
      EC ≈ 0, which collapses the EC-derived NPK to zero. This is expected;
      `soilDry` should be `true`.
- [ ] `npkEstimated: true` — expected until per-soil coefficients are written to
      the probe. N/P/K are derived from conductivity, not measured.
- [ ] Readings drifting shortly after insertion — the probe needs up to 5 minutes
      to settle; `stabilising` should be `true`.
- [ ] Soil pH looks off — the device range is only 3–9, ±0.3. Values outside that
      window are omitted from telemetry by design.

See [docs/hardware/npk-7in1-probe.md](../../docs/hardware/npk-7in1-probe.md).
