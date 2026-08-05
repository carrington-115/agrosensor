// SPDX-License-Identifier: MIT
//
// CalibrationStore — calibration that survives a reflash.
//
// Arduino-only, and deliberately trivial: open, read, hand the bytes to
// CalibrationRecord, close. Every judgement about whether those bytes are
// trustworthy lives in the pure layer where it is tested.
//
// This is the file Calibration.h has referred to since the beginning and which
// did not exist. Without it, `phCalibration` was pinned to identity in main.cpp
// forever: the two-point fit was implemented, tested, and unreachable, because
// nothing could carry a fit across a power cycle.
//
// LittleFS is already mounted for the telemetry spool (lib/Queue), so this
// costs nothing extra in flash layout.

#ifndef AGROSENSOR_CALIBRATION_STORE_H
#define AGROSENSOR_CALIBRATION_STORE_H

#if defined(ARDUINO)

#include <Arduino.h>

#include "CalibrationRecord.h"

namespace calib {

/// Where the record lives. Sits alongside /spool.dat on the same volume.
constexpr const char* kCalibrationPath = "/calib.dat";

class CalibrationStore {
  public:
    /// Loads the stored record into `out`.
    ///
    /// Returns false when there is nothing to load or what is there cannot be
    /// trusted — a fresh node, a wiped filesystem, a torn write. The caller
    /// keeps identity, which means an uncalibrated node reports numbers rather
    /// than nothing.
    ///
    /// Assumes LittleFS is already mounted (SpoolStore::begin does that).
    static bool load(Record& out);

    /// Persists `rec`. Returns false if the write did not complete.
    static bool save(const Record& rec);

    /// Removes the stored record, reverting the node to uncalibrated.
    static bool clear();

    static bool exists();
};

} // namespace calib

#endif // ARDUINO
#endif // AGROSENSOR_CALIBRATION_STORE_H
