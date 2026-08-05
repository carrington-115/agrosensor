// SPDX-License-Identifier: MIT

#include "CalibrationRecord.h"

#include <string.h> // memcpy, for type-punning floats without UB

namespace calib {

namespace {

/// Little-endian float, written through memcpy rather than a pointer cast:
/// type-punning through a cast is undefined behaviour and compiles to the same
/// thing anyway. Both the host and the ESP8266 are little-endian IEEE-754, so
/// a record written on one is readable on the other — which is what makes the
/// round-trip testable at all.
size_t putFloat(uint8_t* p, float v) {
    uint32_t bits = 0;
    memcpy(&bits, &v, sizeof(bits));
    p[0] = static_cast<uint8_t>(bits & 0xFF);
    p[1] = static_cast<uint8_t>((bits >> 8) & 0xFF);
    p[2] = static_cast<uint8_t>((bits >> 16) & 0xFF);
    p[3] = static_cast<uint8_t>((bits >> 24) & 0xFF);
    return 4;
}

size_t getFloat(const uint8_t* p, float& out) {
    const uint32_t bits = static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
                          static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
    memcpy(&out, &bits, sizeof(out));
    return 4;
}

size_t putLinear(uint8_t* p, const Linear& c) {
    size_t n = 0;
    n += putFloat(p + n, c.slope);
    n += putFloat(p + n, c.offset);
    p[n++] = c.valid ? 1 : 0;
    return n;
}

size_t getLinear(const uint8_t* p, Linear& c) {
    size_t n = 0;
    n += getFloat(p + n, c.slope);
    n += getFloat(p + n, c.offset);
    c.valid = p[n++] != 0;
    return n;
}

size_t putNutrient(uint8_t* p, const NutrientFit& f) {
    size_t n = 0;
    n += putFloat(p + n, f.coefficient);
    n += putFloat(p + n, f.offset);
    p[n++] = f.valid ? 1 : 0;
    return n;
}

size_t getNutrient(const uint8_t* p, NutrientFit& f) {
    size_t n = 0;
    n += getFloat(p + n, f.coefficient);
    n += getFloat(p + n, f.offset);
    f.valid = p[n++] != 0;
    return n;
}

} // namespace

uint16_t checksum(const uint8_t* buf, size_t len) {
    if (buf == nullptr) {
        return 0;
    }
    // Fletcher-16. Catches byte reordering and runs of zeros, which a plain
    // additive sum does not — and a run of zeros is exactly what a half-erased
    // flash sector looks like.
    uint16_t sum1 = 0;
    uint16_t sum2 = 0;
    for (size_t i = 0; i < len; ++i) {
        sum1 = static_cast<uint16_t>((sum1 + buf[i]) % 255);
        sum2 = static_cast<uint16_t>((sum2 + sum1) % 255);
    }
    return static_cast<uint16_t>((sum2 << 8) | sum1);
}

size_t serialize(uint8_t* out, size_t cap, const Record& rec) {
    if (out == nullptr || cap < kRecordBytes) {
        return 0;
    }

    size_t n = 0;
    out[n++] = static_cast<uint8_t>(kRecordMagic >> 8);
    out[n++] = static_cast<uint8_t>(kRecordMagic & 0xFF);
    out[n++] = kRecordVersion;

    n += putLinear(out + n, rec.ph);
    n += putNutrient(out + n, rec.nitrogen);
    n += putNutrient(out + n, rec.phosphorus);
    n += putNutrient(out + n, rec.potassium);

    const uint16_t sum = checksum(out, n);
    out[n++] = static_cast<uint8_t>(sum >> 8);
    out[n++] = static_cast<uint8_t>(sum & 0xFF);

    return n;
}

bool deserialize(const uint8_t* in, size_t len, Record& out) {
    if (in == nullptr || len < kRecordBytes) {
        return false;
    }

    const uint16_t magic = static_cast<uint16_t>(in[0]) << 8 | in[1];
    if (magic != kRecordMagic) {
        return false;
    }
    if (in[2] != kRecordVersion) {
        // Fields have moved. Reading them anyway would apply one nutrient's
        // coefficient to another, which is undetectable downstream.
        return false;
    }

    const size_t bodyLen = kRecordBytes - 2;
    const uint16_t stored = static_cast<uint16_t>(in[bodyLen]) << 8 | in[bodyLen + 1];
    if (stored != checksum(in, bodyLen)) {
        return false;
    }

    // Decode into a local first: a caller whose record fails partway through
    // must keep whatever calibration it already had.
    Record tmp;
    size_t n = 3; // past magic and version
    n += getLinear(in + n, tmp.ph);
    n += getNutrient(in + n, tmp.nitrogen);
    n += getNutrient(in + n, tmp.phosphorus);
    n += getNutrient(in + n, tmp.potassium);

    out = tmp;
    return true;
}

} // namespace calib
