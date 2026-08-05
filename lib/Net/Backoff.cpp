// SPDX-License-Identifier: MIT

#include "Backoff.h"

namespace net {

uint32_t backoffDelayMs(uint32_t attempt, uint32_t baseMs, uint32_t maxMs) {
    if (maxMs < baseMs) {
        maxMs = baseMs;
    }

    // A uint32_t cannot double more than 32 times without saturating, so any
    // attempt beyond that is already pinned at the cap. Bounds the loop for a
    // node that has been offline for weeks.
    if (attempt >= 32) {
        return maxMs;
    }

    uint32_t delay = baseMs;
    for (uint32_t i = 0; i < attempt; ++i) {
        // Check before doubling, not after. Testing the result would need the
        // overflow to have already happened.
        if (delay >= maxMs || delay > (maxMs >> 1)) {
            return maxMs;
        }
        delay <<= 1;
    }
    return delay > maxMs ? maxMs : delay;
}

} // namespace net
