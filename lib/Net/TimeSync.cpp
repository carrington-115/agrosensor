// SPDX-License-Identifier: MIT

#include "TimeSync.h"

#if defined(ARDUINO)

#include <time.h>

#include "NetTypes.h"

namespace net {

void TimeSync::begin(const char* primary, const char* secondary) {
    // Zero offset, zero DST: the payload carries UTC epoch seconds and nothing
    // else, so there is no local time for the node to get wrong.
    configTime(0, 0, primary, secondary);
}

uint32_t TimeSync::epoch() const {
    const time_t now = time(nullptr);
    if (now <= 0) {
        return 0;
    }
    const uint32_t seconds = static_cast<uint32_t>(now);

    // The gate. Before SNTP lands, time() returns a small number that would
    // serialise as a perfectly well-formed 1970 timestamp.
    return epochIsPlausible(seconds) ? seconds : 0;
}

} // namespace net

#endif // ARDUINO
