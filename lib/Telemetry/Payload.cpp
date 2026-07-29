// SPDX-License-Identifier: MIT

#include "Payload.h"

#include <stdarg.h>
#include <stdio.h>

namespace telemetry {

namespace {

/// Bounded appender. Once it overflows it stays overflowed, so the caller finds
/// out from one check at the end rather than after every append.
class Writer {
  public:
    Writer(char* out, size_t cap) : out_(out), cap_(cap) {
        if (out_ != nullptr && cap_ > 0) {
            out_[0] = '\0';
        } else {
            ok_ = false;
        }
    }

    void printf(const char* fmt, ...) {
        if (!ok_) {
            return;
        }
        va_list args;
        va_start(args, fmt);
        const int n = vsnprintf(out_ + len_, cap_ - len_, fmt, args);
        va_end(args);

        if (n < 0 || static_cast<size_t>(n) >= cap_ - len_) {
            ok_ = false; // truncated — the document is unusable
            return;
        }
        len_ += static_cast<size_t>(n);
    }

    /// Writes a comma before every field except the first in the current object.
    void separator(bool& first) {
        if (first) {
            first = false;
        } else {
            printf(",");
        }
    }

    void field(bool& first, const char* key, float value, int decimals) {
        separator(first);
        printf("\"%s\":%.*f", key, decimals, static_cast<double>(value));
    }

    void field(bool& first, const char* key, uint32_t value) {
        separator(first);
        printf("\"%s\":%lu", key, static_cast<unsigned long>(value));
    }

    void field(bool& first, const char* key, int32_t value) {
        separator(first);
        printf("\"%s\":%ld", key, static_cast<long>(value));
    }

    void field(bool& first, const char* key, bool value) {
        separator(first);
        printf("\"%s\":%s", key, value ? "true" : "false");
    }

    void stringField(bool& first, const char* key, const char* value) {
        separator(first);
        printf("\"%s\":\"%s\"", key, value != nullptr ? value : "");
    }

    bool ok() const { return ok_; }
    size_t length() const { return len_; }

  private:
    char* out_;
    size_t cap_;
    size_t len_ = 0;
    bool ok_ = true;
};

} // namespace

size_t buildJson(char* out, size_t cap, const Snapshot& s) {
    if (out == nullptr || cap == 0) {
        return 0;
    }

    Writer w(out, cap);
    bool top = true;

    w.printf("{");
    w.field(top, "v", static_cast<uint32_t>(1));
    w.stringField(top, "sensorId", s.sensorId);

    // Omitted when NTP has not synced, so the server stamps arrival time
    // instead of trusting a device clock that is known to be wrong.
    if (s.epoch != 0) {
        w.field(top, "ts", s.epoch);
    }

    // --- readings -----------------------------------------------------------
    w.separator(top);
    w.printf("\"readings\":{");
    bool r = true;

    if (s.hasSoilTemperature) {
        w.field(r, "temperature", s.soilTemperature, 1);
    }
    if (s.hasMoisture) {
        w.field(r, "moisture", s.moisture, 1);
    }
    if (s.hasSalinity) {
        w.field(r, "salinity", s.salinity, 3);
    }
    if (s.hasSoilPh) {
        w.field(r, "phSoil", s.soilPh, 2);
    }
    if (s.hasNpk) {
        w.separator(r);
        w.printf("\"npk\":{\"nitrogen\":%u,\"phosphorus\":%u,\"potassium\":%u}",
                 static_cast<unsigned>(s.nitrogen), static_cast<unsigned>(s.phosphorus),
                 static_cast<unsigned>(s.potassium));
    }
    if (s.hasWaterPh) {
        w.field(r, "phWater", s.waterPh, 2);
    }
    // Published under its own key rather than merged into "temperature": the
    // two are different physical quantities, and this one exists mainly to
    // temperature-compensate the water pH.
    if (s.hasWaterTemperature) {
        w.field(r, "waterTemperature", s.waterTemperature, 1);
    }
    if (s.hasLight) {
        w.field(r, "sunlight", s.light, 0);
    }
    if (s.hasWaterLevel) {
        w.field(r, "waterLevel", s.waterLevel, 0);
    }
    w.printf("}");

    // --- quality ------------------------------------------------------------
    w.separator(top);
    w.printf("\"quality\":{");
    bool q = true;
    w.field(q, "npkEstimated", s.npkEstimated);
    w.field(q, "stabilising", s.stabilising);
    w.field(q, "soilDry", s.soilDry);
    w.printf("}");

    // --- diagnostics --------------------------------------------------------
    w.separator(top);
    w.printf("\"diag\":{");
    bool d = true;
    if (s.hasRssi) {
        w.field(d, "rssi", static_cast<int32_t>(s.rssi));
    }
    w.field(d, "uptime", s.uptimeSeconds);
    w.stringField(d, "fw", s.firmware);
    w.printf("}");

    w.printf("}");

    return w.ok() ? w.length() : 0;
}

} // namespace telemetry
