// SPDX-License-Identifier: MIT
//
// Uplink — the seam between "a reading exists" and "a reading reached the app".
//
// Pure interface: no Arduino.h, no transport. main.cpp holds an `Uplink&` and
// never names HTTP, which is the point. The backend does not exist yet
// (app/agro-app-backend/ is empty), so the shape of delivery is going to change
// — plain HTTP now, TLS later, possibly MQTT after that. Each of those is a new
// subclass and one changed line in the composition root, rather than surgery on
// the sampling loop.
//
// It also makes the publish path testable in principle: a fake Uplink can be
// constructed on the host. That is not done today only because the scheduling
// around it lives in main.cpp, which is not host-compiled.
//
// See docs/integration/dashboard-contract.md.

#ifndef AGROSENSOR_UPLINK_H
#define AGROSENSOR_UPLINK_H

#include <stddef.h>

#include "NetTypes.h"

namespace net {

class Uplink {
  public:
    virtual ~Uplink() = default;

    /// Sends one already-serialised telemetry document.
    ///
    /// `json` is NUL-terminated and `len` excludes the terminator. Implementations
    /// must not modify it: the caller may hand the same buffer back on a retry.
    ///
    /// Always returns a result; never blocks longer than its configured timeout,
    /// because the caller is inside a loop() that must return to the SDK.
    virtual PublishResult publish(const char* json, size_t len) = 0;

    /// Whether an attempt is worth making at all. Checking this first keeps
    /// `[net] offline` out of the log as a stream of failed connects.
    virtual bool online() const = 0;
};

} // namespace net

#endif // AGROSENSOR_UPLINK_H
