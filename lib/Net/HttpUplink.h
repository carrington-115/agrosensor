// SPDX-License-Identifier: MIT
//
// HttpUplink — the concrete transport behind net::Uplink.
//
// Arduino-only, and deliberately dull: open, POST, classify, close. Every
// judgement it makes about the result is delegated to net::classifyStatus(),
// which is pure and tested. That is the whole reason the mapping lives in
// NetTypes rather than here.
//
// PLAIN HTTP, ON PURPOSE, FOR NOW. BearSSL costs ~16-22 KB of heap per
// handshake on top of WiFi, and the ingest endpoint does not exist yet — so the
// payload gets proved against tools/mock-ingest.py before that pressure is
// added. The consequence is real and must not be forgotten: the device token
// crosses the network in clear. Acceptable on a lab LAN, NOT acceptable in the
// field. Tracked as N1 in docs/ROADMAP.md.
//
// Swapping to TLS later means a sibling class and one changed line in
// main.cpp — nothing in the sampling loop knows this class exists.

#ifndef AGROSENSOR_HTTP_UPLINK_H
#define AGROSENSOR_HTTP_UPLINK_H

#if defined(ARDUINO)

#include <Arduino.h>

#include "NetTypes.h"
#include "Uplink.h"
#include "WifiLink.h"

namespace net {

/// Header carrying the per-device shared secret. The ingest route validates it
/// server-side and writes with a service-role key that never leaves the server.
/// See docs/integration/dashboard-contract.md — the device must NOT write to
/// PostgREST directly.
constexpr const char* kTokenHeader = "X-Device-Token";

class HttpUplink : public Uplink {
  public:
    /// `url` and `token` must both be non-empty, or every publish reports
    /// NotConfigured. An empty token is treated as misconfiguration rather than
    /// as "send it anyway": a node that ships data unauthenticated to a real
    /// endpoint is a worse outcome than one that visibly refuses to.
    HttpUplink(const WifiLink& link, const char* url, const char* token, uint32_t timeoutMs)
        : link_(link), url_(url), token_(token), timeoutMs_(timeoutMs) {}

    PublishResult publish(const char* json, size_t len) override;

    bool online() const override { return link_.connected(); }

  private:
    const WifiLink& link_;
    const char* url_;
    const char* token_;
    uint32_t timeoutMs_;
};

} // namespace net

#endif // ARDUINO
#endif // AGROSENSOR_HTTP_UPLINK_H
