// SPDX-License-Identifier: MIT
//
// Backoff — how long to wait before retrying a failed publish.
//
// Pure: no Arduino.h, no timers, no state. The caller owns the attempt counter
// and the millis() deadline; this only answers "how long".
//
// Deliberately deterministic — no jitter. Jitter exists to stop a fleet
// stampeding a recovering server, and a field of nodes on a one-minute sampling
// cadence is not that fleet. Determinism buys an assertable test instead, which
// is the better trade here. Revisit if nodes are ever deployed densely enough
// to synchronise.

#ifndef AGROSENSOR_BACKOFF_H
#define AGROSENSOR_BACKOFF_H

#include <stdint.h>

namespace net {

/// Delay before retry number `attempt` (zero-based: 0 is the first retry).
///
/// Doubles per attempt from `baseMs`, clamped to `maxMs`. Saturates rather than
/// overflowing, so a node that has been offline for a week still returns
/// `maxMs` instead of wrapping to zero and hammering the endpoint.
uint32_t backoffDelayMs(uint32_t attempt, uint32_t baseMs, uint32_t maxMs);

} // namespace net

#endif // AGROSENSOR_BACKOFF_H
