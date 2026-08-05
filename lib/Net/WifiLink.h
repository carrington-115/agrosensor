// SPDX-License-Identifier: MIT
//
// WifiLink — association, provisioning, and signal strength.
//
// Arduino-only; the whole file compiles to nothing on the host, which is what
// keeps `pio test -e native` buildable. There is no logic here worth testing:
// it holds no state the SDK does not already hold, and every decision it makes
// is "ask the SDK".
//
// Two provisioning paths, and the choice between them is a bench-versus-field
// distinction rather than a preference:
//
//   Credentials compiled in (secrets.h) -> connect directly. For bench work,
//   where raising a captive portal on every reflash is a nuisance.
//
//   No credentials -> WiFiManager captive portal. For the field, where nobody
//   is going to rebuild firmware to change an SSID.
//
// The portal is given a TIMEOUT, and that is the important part. WiFiManager's
// autoConnect() otherwise blocks forever, which would mean an unprovisioned
// node never reads a sensor. With the timeout it falls through and behaves
// exactly like an offline node: sample, spool, retry.

#ifndef AGROSENSOR_WIFI_LINK_H
#define AGROSENSOR_WIFI_LINK_H

#if defined(ARDUINO)

#include <Arduino.h>

namespace net {

class WifiLink {
  public:
    /// `portalSsid` names the access point raised when provisioning is needed.
    /// `portalTimeoutS` bounds how long that blocks.
    WifiLink(const char* portalSsid, uint16_t portalTimeoutS)
        : portalSsid_(portalSsid), portalTimeoutS_(portalTimeoutS) {}

    /// Associates, provisioning through the portal if needed.
    ///
    /// Blocks for at most `portalTimeoutS`. Returns whether the node came up
    /// connected — false is not fatal and must not stop the caller.
    ///
    /// Pass empty strings to force the portal path.
    bool begin(const char* ssid, const char* password);

    /// Call from loop(). Nudges a dropped association at most every
    /// `retryIntervalMs`; never blocks.
    void poll(uint32_t now, uint32_t retryIntervalMs);

    bool connected() const;

    /// dBm. Only meaningful while connected.
    int16_t rssi() const;

    /// Dotted-quad address, or "0.0.0.0" when down. Static buffer, never null.
    const char* address() const;

  private:
    const char* portalSsid_;
    uint16_t portalTimeoutS_;
    uint32_t nextRetryAt_ = 0;
    mutable char address_[16] = {0};
};

} // namespace net

#endif // ARDUINO
#endif // AGROSENSOR_WIFI_LINK_H
