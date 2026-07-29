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
