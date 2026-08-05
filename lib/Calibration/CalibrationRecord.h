// SPDX-License-Identifier: MIT
//
// CalibrationRecord — the on-flash form of a node's calibration.
//
// Pure: no filesystem, no Arduino.h. CalibrationStore does the LittleFS I/O;
// the layout, the versioning and the integrity check live here where they can
// be tested, because every one of them is a decision and a corrupt record read
// as a valid one silently rescales every reading the node ever publishes.
//
// Three defences, in order of what they catch:
//
//   MAGIC    a file that is not ours at all
//   VERSION  a record written by different firmware, whose fields have moved
//   CHECKSUM a torn write or a decaying flash cell
//
// Any of them failing means "no calibration", never "partial calibration".
// Falling back to identity gives an uncalibrated node that still reports
// numbers; adopting half a record gives a confidently wrong one.

#ifndef AGROSENSOR_CALIBRATION_RECORD_H
#define AGROSENSOR_CALIBRATION_RECORD_H

#include <stddef.h>
#include <stdint.h>

#include "Calibration.h"

namespace calib {

/// Bumped whenever the byte layout changes. An older or newer record is
/// rejected rather than reinterpreted.
constexpr uint8_t kRecordVersion = 1;

/// Identifies the blob as ours before anything else is read.
constexpr uint16_t kRecordMagic = 0x4147; // "AG"

/// Everything a calibrated node needs to survive a reflash.
struct Record {
    Linear ph;                ///< water pH two-point fit
    NutrientFit nitrogen;     ///< EC -> N
    NutrientFit phosphorus;   ///< EC -> P
    NutrientFit potassium;    ///< EC -> K
};

/// Exact serialised size. Fixed, not computed at runtime: a record that changes
/// length between builds is a record that silently reads as corrupt.
constexpr size_t kRecordBytes = 2 + 1 + 9 + 3 * 9 + 2; // magic, version, pH, NPK, checksum

/// Writes `rec` into `out`. Returns bytes written, or 0 if `out` is null or
/// `cap` is below kRecordBytes.
size_t serialize(uint8_t* out, size_t cap, const Record& rec);

/// Reads a record from `in` into `out`.
///
/// Returns false — leaving `out` untouched — for a short buffer, a bad magic,
/// an unknown version, or a failed checksum.
bool deserialize(const uint8_t* in, size_t len, Record& out);

/// The checksum used above. Exposed for tests; a plain Fletcher-16, which is
/// enough to catch a torn write and costs nothing. This is corruption
/// detection, not authentication.
uint16_t checksum(const uint8_t* buf, size_t len);

} // namespace calib

#endif // AGROSENSOR_CALIBRATION_RECORD_H
