// SPDX-License-Identifier: MIT

#include "Calibration.h"

#include <math.h>

namespace calib {

namespace {
/// Minimum separation between two raw calibration readings. Below this the fit
/// is numerically meaningless — a slope derived from near-identical raws would
/// amplify sensor noise into a wildly wrong scale factor.
constexpr float kMinRawSeparation = 1e-6f;

/// Coldest physically sensible temperature, guarding against a garbage sensor
/// reading (or a decoded-as-unsigned negative) producing a negative kelvin.
constexpr float kMinTempC = -kKelvinOffset + 1.0f;

bool isFinite(float v) { return !isnan(v) && !isinf(v); }
} // namespace

Linear identity() {
    Linear c;
    c.slope = 1.0f;
    c.offset = 0.0f;
    c.valid = true;
    return c;
}

Linear fitTwoPoint(const Point& a, const Point& b) {
    Linear c; // valid == false by default

    if (!isFinite(a.raw) || !isFinite(b.raw) || !isFinite(a.ph) || !isFinite(b.ph)) {
        return c;
    }

    const float dRaw = b.raw - a.raw;
    if (fabsf(dRaw) < kMinRawSeparation) {
        // Both buffers read the same value. Either the probe never left the
        // first solution or it is dead. Refuse the fit rather than divide by
        // ~zero and produce an enormous slope.
        return c;
    }

    c.slope = (b.ph - a.ph) / dRaw;
    c.offset = a.ph - c.slope * a.raw;

    if (!isFinite(c.slope) || !isFinite(c.offset)) {
        return c;
    }

    c.valid = true;
    return c;
}

float apply(const Linear& cal, float raw) {
    if (!cal.valid) {
        return raw;
    }
    return cal.slope * raw + cal.offset;
}

NutrientFit identityNutrient() {
    NutrientFit f; // coefficient 1, offset 0, valid == false
    return f;
}

NutrientFit fitNutrient(const NutrientPoint* points, size_t n) {
    NutrientFit f; // valid == false by default

    if (points == nullptr || n < kMinNutrientPoints) {
        return f;
    }

    float sumX = 0.0f, sumY = 0.0f, sumXX = 0.0f, sumXY = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float x = points[i].ec;
        const float y = points[i].lab;
        if (!isFinite(x) || !isFinite(y)) {
            // One bad row invalidates the whole fit rather than skewing it
            // quietly. A lab result nobody can explain is worth stopping for.
            return f;
        }
        sumX += x;
        sumY += y;
        sumXX += x * x;
        sumXY += x * y;
    }

    const float count = static_cast<float>(n);
    const float denominator = count * sumXX - sumX * sumX;

    // Proportional to the variance of the EC values. Near zero means every
    // sample was taken at effectively the same conductivity, so there is no
    // range to fit across — the slope would be noise divided by noise.
    if (fabsf(denominator) < kMinRawSeparation) {
        return f;
    }

    f.coefficient = (count * sumXY - sumX * sumY) / denominator;
    f.offset = (sumY - f.coefficient * sumX) / count;

    if (!isFinite(f.coefficient) || !isFinite(f.offset)) {
        return f;
    }

    f.valid = true;
    return f;
}

float applyNutrient(const NutrientFit& fit, float ec) {
    if (!fit.valid) {
        return ec;
    }
    return fit.coefficient * ec + fit.offset;
}

float slopeMvAt(float tempC) {
    if (!isFinite(tempC) || tempC < kMinTempC) {
        return kSlopeAt25Mv;
    }
    return kNernstMvPerKelvin * (tempC + kKelvinOffset);
}

float compensate(float ph, float actualTempC, float assumedTempC) {
    if (!isFinite(ph) || !isFinite(actualTempC) || !isFinite(assumedTempC)) {
        return ph;
    }
    if (actualTempC < kMinTempC || assumedTempC < kMinTempC) {
        return ph;
    }

    const float actualK = actualTempC + kKelvinOffset;
    const float assumedK = assumedTempC + kKelvinOffset;
    if (actualK <= 0.0f) {
        return ph;
    }

    // The uncompensated figure was computed as
    //     ph_reported = 7 - mV / slope(assumed)
    // while physically
    //     mV = -slope(actual) * (ph_true - 7)
    // Eliminating mV gives
    //     ph_true = 7 + (ph_reported - 7) * slope(assumed) / slope(actual)
    // and since slope is proportional to absolute temperature, that ratio is
    // just assumedK / actualK.
    return kNeutralPh + (ph - kNeutralPh) * (assumedK / actualK);
}

} // namespace calib
