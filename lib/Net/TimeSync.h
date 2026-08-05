// SPDX-License-Identifier: MIT
//
// TimeSync — SNTP, and the refusal to guess.
//
// Arduino-only. The one decision worth making lives in net::epochIsPlausible(),
// which is pure and tested; this is the SDK call around it.
//
// Why the node bothers with a clock at all: buffered readings replayed after an
// outage carry their ORIGINAL timestamp. Without that, an hour of spooled data
// arrives stamped with the moment the link came back and collapses into a
// single point — which is worse than useless, because it looks like real data.
//
// And why it refuses to guess: an absent `ts` tells the server to stamp arrival
// time, which is honest and slightly wrong. A ts of 1970, or a half-initialised
// SNTP value, is confidently wrong and nothing downstream can detect it. So
// epoch() reports 0 until the clock is plausible, and the payload omits the
// field. See docs/integration/dashboard-contract.md.

#ifndef AGROSENSOR_TIME_SYNC_H
#define AGROSENSOR_TIME_SYNC_H

#if defined(ARDUINO)

#include <Arduino.h>

namespace net {

class TimeSync {
  public:
    /// Starts SNTP against the given servers, in UTC.
    ///
    /// Non-blocking: the SDK syncs in the background and the first readings
    /// simply go out without a `ts`. Nothing waits on a clock.
    void begin(const char* primary, const char* secondary);

    /// Unix epoch seconds, or 0 when the clock is not yet trustworthy.
    uint32_t epoch() const;

    /// Whether epoch() would return a usable value.
    bool synced() const { return epoch() != 0; }
};

} // namespace net

#endif // ARDUINO
#endif // AGROSENSOR_TIME_SYNC_H
