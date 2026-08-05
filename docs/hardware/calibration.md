<!-- SPDX-License-Identifier: CC-BY-4.0 -->

# Calibration

Three separate concerns, with very different levels of achievable accuracy. The
maths lives in [`lib/Calibration`](../../lib/Calibration/Calibration.h) and is
covered by host-side tests.

---

## 1. Water pH — two-point calibration

**What you need:** pH 4.01 and 7.00 buffer sachets, plus 10.01 for verification.
Distilled water for rinsing.

**Why:** glass electrodes drift. An uncalibrated electrode can be a full pH unit
out, which is worse than useless for anything that drives a decision.

### Procedure

1. Rinse the electrode in distilled water. Blot, don't wipe — rubbing the glass
   membrane damages it.
2. Immerse in **pH 7.00** buffer. Wait for the reading to stabilise (tens of
   seconds, not instantly). Record the raw value.
3. Rinse. Immerse in **pH 4.01**. Wait, record.
4. Feed both points to `calib::fitTwoPoint()` to get slope and offset.
5. **Verify against pH 10.01** — a held-out check, not a fit input. Expect
   **±0.1–0.3 pH**. Wider than that means a tired electrode or a bad fit.

### Notes

- `fitTwoPoint` returns `valid == false` if the two raw readings are identical or
  nearly so. That means the probe never left the first solution, or it is dead.
  Keep the previous calibration rather than adopting an invalid one — `apply()`
  passes values through unchanged for an invalid fit, so the node degrades to
  uncalibrated rather than to garbage.
- Recalibrate roughly **every six months**, more often in dirty water.
- **Store the electrode wet** — KCl storage solution or pH 4 buffer, never dry, or
  the membrane degrades permanently.
- Whether this corrects a raw value or post-corrects the board's own output
  depends on the Phase B protocol findings.

---

## 2. Temperature compensation (automatic)

The Nernst slope — about 59.16 mV per pH unit at 25 °C — is itself proportional to
absolute temperature. A figure computed assuming 25 °C over-states the deviation
from 7 in warm solution and under-states it in cold.

`calib::compensate()` corrects this, pivoting on pH 7:

```
ph_true = 7 + (ph_reported - 7) × (assumedK / actualK)
```

Consequences worth knowing:

- pH 7 is the isopotential point — zero millivolts — so temperature cannot move
  it. This is a physical invariant and there is a test asserting it.
- Warm solution pulls the corrected value **toward** 7; cold pushes it **away**.
  At 40 °C a reported pH 4 becomes ≈4.14; at 5 °C it becomes ≈3.78.
- The correction is symmetric about 7, so the alkaline side moves by the same
  amount in the opposite direction.

**⚠ Do not compensate twice.** If the 4-in-1 board already compensates internally,
applying this again doubles the error rather than cancelling it. That is what
`PH4IN1_SELF_COMPENSATES` guards, and it is
[a Phase B question](ph-4in1-protocol.md#step-4--settle-the-compensation-question).

---

## 3. Soil NPK coefficients — the honest limits

**The probe does not measure N, P or K.** It measures bulk conductivity and
back-calculates all three with a linear fit. Out of the factory, the three values
are one EC measurement wearing three scaling factors. See
[`npk-7in1-probe.md`](npk-7in1-probe.md).

So "calibrating NPK" means something different from calibrating pH: you are
establishing the EC→nutrient correlation **for your specific soil**, and it cannot
be done with a bench solution.

### Workflow

1. **Send soil samples to a lab.** There is no substitute. Take them from the same
   spots and depths where the probe sits, at the same time as a probe reading.
2. Record the probe's EC alongside each lab result.
3. Derive a coefficient and offset per nutrient from those pairs with
   [`calib::fitNutrient()`](../../lib/Calibration/Calibration.h). More sample
   points across your actual range gives a more honest fit; points at similar EC
   give you a line through noise, and `fitNutrient` **refuses** that case rather
   than returning a confident slope derived from no variation.
4. Store the fits — then `npkEstimated` becomes `false` on its own, because it is
   computed from whether valid fits exist rather than hardcoded. See below.

### Two places the coefficients can live — pick ONE

**Host-side (what the firmware does).** The fits are stored in `/calib.dat` and
applied to the probe's raw EC in `buildSnapshot()`. Reversible, host-testable,
and it needs no writes to the device.

**Device-side.** `soil::Port::writeCoefficients()` pushes the three floats into
the probe's IEEE-754 coefficient registers using Modbus function `0x10`. The
values then apply to any Modbus master that reads the probe, not just this node.

> **⚠ Doing both applies the correlation twice.** The result is well-formed,
> plausible, and wrong. There is no way to detect it downstream.
>
> **⚠ `soil::kNpkCoefficientRegister` is unverified.** The manual confirms the
> coefficient registers exist but not their addresses. The N/P/K registers are
> read/**write**, so a misplaced write is silent and not undoable. Confirm the
> address with a USB-RS485 dongle and an independent Modbus poller first, and
> check that a written float round-trips — word order across two registers is a
> per-vendor choice, and a swapped pair decodes to a wildly wrong but perfectly
> well-formed number. Tracked as S1 in [`../ROADMAP.md`](../ROADMAP.md).

Unless you specifically need other masters to see calibrated values, prefer
host-side. It is the reversible option.

### Until you have done this

- `npkEstimated` stays `true` in every payload, and
  [`../integration/dashboard-contract.md`](../integration/dashboard-contract.md)
  says nothing downstream may build fertiliser recommendations while it is set.
- Treat N/P/K as **relative trend indicators** — same probe, same field, over
  time. They are genuinely useful for comparing plots or spotting change.
- Do not build fertiliser recommendations on the absolute mg/kg figures.
- **Expect zeros in dry soil.** No moisture → no ion conduction → EC ≈ 0 → derived
  NPK collapses to 0. That is correct behaviour; `Reading::likelyDry` distinguishes
  it from a fault.

### Also

- Soil pH from this probe has a range of only **3–9** with ±0.3 accuracy. It is
  indicative. `Reading::phInRange` flags values outside that window, and telemetry
  omits them rather than publishing a number the consumer cannot evaluate.
- The manual recommends recalibration roughly **monthly**, more often in difficult
  soils.
- Allow **up to 5 minutes** after insertion before trusting any reading
  (`STABILISATION_MS`).

---

## 4. Light — not calibrated, and labelled as such

The LDR gives a relative brightness value, not lux. Two honest options:

- Publish the raw/relative value and label it plainly. This is what the firmware
  currently does, and the driver comment says so explicitly.
- Fit a rough curve against a phone light meter or a real lux meter, and document
  the fit and its error.

What you must not do is present an uncalibrated LDR reading as lux. The dashboard
labels its `sunlight` column "lux", which is a mismatch recorded in
[`../integration/dashboard-contract.md`](../integration/dashboard-contract.md).

---

## Persistence

Calibration constants live in LittleFS at `/calib.dat` and are loaded during
`setup()`, so they survive a reflash.

The split is deliberate. `lib/Calibration/CalibrationRecord.{h,cpp}` owns the
byte layout, the version byte and the checksum, and is pure — so every way a
record can be wrong is reproducible on the host.
`lib/Calibration/CalibrationStore.{h,cpp}` is the LittleFS wrapper and contains
no judgement at all.

**Any integrity failure means "no calibration", never "partial calibration".**
A bad magic, an unrecognised version, or a failed checksum all fall back to
identity: an uncalibrated node that still reports numbers, and reports them
flagged as uncalibrated. Adopting half a record would give a confidently wrong
one, and nothing downstream could detect it.
