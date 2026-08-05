// SPDX-License-Identifier: MIT
//
// Calibration — pH two-point calibration and Nernst temperature compensation.
//
// Pure math: no Arduino.h, no filesystem, no globals. The byte layout lives in
// CalibrationRecord (also pure) and the LittleFS I/O in CalibrationStore
// (Arduino-only), so that the maths stays host-testable.
//
// Background. A pH glass electrode develops a potential across its membrane
// that follows the Nernst relationship. At 25 °C, pH 7 sits at ~0 mV and each
// pH unit away from 7 shifts the output by ~59.16 mV — positive as it turns
// acidic, negative as it turns alkaline.
//
// The catch that makes this module necessary: that 59.16 mV/pH figure is itself
// proportional to absolute temperature. A meter that assumes 25 °C will
// over-report the deviation from 7 in warm solution and under-report it in cold
// solution. Compensating means dividing out the ratio of the two slopes.
//
// See docs/hardware/calibration.md and docs/modules/Calibration.md.

#ifndef AGROSENSOR_CALIBRATION_H
#define AGROSENSOR_CALIBRATION_H

#include <stddef.h>
#include <stdint.h>

namespace calib {

/// Reference temperature for an uncompensated electrode slope.
constexpr float kReferenceTempC = 25.0f;

/// The electrode's isopotential point — the pH at which output is ~0 mV and
/// temperature has no effect. Compensation pivots around this value.
constexpr float kNeutralPh = 7.0f;

/// Electrode slope at kReferenceTempC, in mV per pH unit.
constexpr float kSlopeAt25Mv = 59.16f;

/// 2.303 * R / F, in mV per kelvin per pH unit. Multiply by absolute
/// temperature to get the theoretical slope at that temperature.
constexpr float kNernstMvPerKelvin = 0.1984f;

/// Absolute-zero offset for °C -> K.
constexpr float kKelvinOffset = 273.15f;

/// A linear map from a raw sensor value to pH: `ph = slope * raw + offset`.
struct Linear {
    float slope = 1.0f;
    float offset = 0.0f;
    /// False when the fit could not be computed (see fitTwoPoint).
    bool valid = false;
};

/// One calibration observation: what the sensor read while sitting in a buffer
/// of known pH.
struct Point {
    float raw = 0.0f;
    float ph = 0.0f;
};

/// Identity calibration — passes raw values through untouched. Used before any
/// calibration has been performed, so an uncalibrated node still produces
/// numbers rather than nothing.
Linear identity();

/// Fits a straight line through two calibration points.
///
/// Standard buffers are pH 4.01 and 7.00; a third at 10.01 is then used as a
/// held-out accuracy check rather than as a fit input.
///
/// Returns `valid == false` when the two raw readings are equal (or too close
/// to separate), because that would divide by zero. A caller receiving an
/// invalid fit should keep its previous calibration rather than adopt this one.
Linear fitTwoPoint(const Point& a, const Point& b);

/// Applies a fit. Returns `raw` unchanged if the fit is invalid, so a bad
/// calibration degrades to uncalibrated output rather than to garbage.
float apply(const Linear& cal, float raw);

/// Theoretical electrode slope at `tempC`, in mV per pH unit.
/// Returns kSlopeAt25Mv for physically impossible temperatures.
float slopeMvAt(float tempC);

// ---------------------------------------------------------------------------
// Soil nutrients — a different kind of calibration
// ---------------------------------------------------------------------------
//
// Calibrating pH means correcting a sensor that drifts. Calibrating NPK means
// something else entirely, because the probe HAS NO NPK SENSOR: it measures
// bulk conductivity and back-calculates all three nutrients with a linear fit.
// Out of the factory those three numbers are one EC measurement wearing three
// scaling factors.
//
// So "calibrating NPK" means establishing the EC->nutrient correlation for one
// specific soil, and it cannot be done with a bench solution — only with lab
// assays of samples taken where the probe sits, paired with the probe's EC at
// the same moment. Two points at similar EC give you a line through noise; more
// points across the real range give an honest fit. See
// docs/hardware/calibration.md.
//
// This is a per-nutrient fit, not a shared one: nitrogen, phosphorus and
// potassium correlate with conductivity differently in the same soil.

/// A per-nutrient EC -> mg/kg map: `value = coefficient * ec + offset`.
struct NutrientFit {
    float coefficient = 1.0f;
    float offset = 0.0f;
    /// False when no usable fit exists. Values then pass through untouched.
    bool valid = false;
};

/// One lab-paired observation: the probe's conductivity reading, and what the
/// laboratory measured in the same soil.
struct NutrientPoint {
    float ec = 0.0f;  ///< µS/cm, as the probe reports it
    float lab = 0.0f; ///< mg/kg, from the assay
};

/// Fewer points than this cannot define a line.
constexpr size_t kMinNutrientPoints = 2;

/// No-op fit. Values pass through, and npkEstimated stays true.
NutrientFit identityNutrient();

/// Least-squares fit through `n` lab-paired observations.
///
/// Returns `valid == false` when there are fewer than kMinNutrientPoints, or
/// when the EC values are all effectively identical — which means the samples
/// did not span a range and the "fit" would be a line through one point with
/// noise for a slope. Refusing is the honest outcome: a confident coefficient
/// derived from no variation is worse than none, because it looks calibrated.
NutrientFit fitNutrient(const NutrientPoint* points, size_t n);

/// Applies a nutrient fit to a conductivity reading.
///
/// Returns `ec` unchanged for an invalid fit — the same degrade-to-uncalibrated
/// discipline as apply(), and it matches what the probe itself reports.
float applyNutrient(const NutrientFit& fit, float ec);

/// Corrects a pH figure that was derived using the 25 °C slope, given the
/// solution's actual temperature.
///
/// Pivots around kNeutralPh: a reading of exactly 7 is unaffected at any
/// temperature, which is the physical behaviour of the isopotential point.
/// Warm solution pulls the corrected value toward 7; cold pushes it away.
///
/// `assumedTempC` is the temperature the uncompensated figure was computed at —
/// 25 °C unless the source device says otherwise.
float compensate(float ph, float actualTempC, float assumedTempC = kReferenceTempC);

} // namespace calib

#endif // AGROSENSOR_CALIBRATION_H
