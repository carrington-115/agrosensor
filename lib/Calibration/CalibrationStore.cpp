// SPDX-License-Identifier: MIT

#include "CalibrationStore.h"

#if defined(ARDUINO)

#include <LittleFS.h>

namespace calib {

bool CalibrationStore::exists() {
    return LittleFS.exists(kCalibrationPath);
}

bool CalibrationStore::load(Record& out) {
    File f = LittleFS.open(kCalibrationPath, "r");
    if (!f) {
        return false;
    }

    uint8_t buf[kRecordBytes] = {0};
    const size_t got = f.read(buf, sizeof(buf));
    f.close();

    if (got != sizeof(buf)) {
        return false;
    }
    return deserialize(buf, got, out);
}

bool CalibrationStore::save(const Record& rec) {
    uint8_t buf[kRecordBytes] = {0};
    const size_t n = serialize(buf, sizeof(buf), rec);
    if (n != sizeof(buf)) {
        return false;
    }

    File f = LittleFS.open(kCalibrationPath, "w");
    if (!f) {
        return false;
    }
    const bool ok = f.write(buf, n) == n;
    f.close();
    return ok;
}

bool CalibrationStore::clear() {
    if (!exists()) {
        return true;
    }
    return LittleFS.remove(kCalibrationPath);
}

} // namespace calib

#endif // ARDUINO
