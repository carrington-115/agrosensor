// SPDX-License-Identifier: MIT

#include "WifiLink.h"

#if defined(ARDUINO)

#include <ESP8266WiFi.h>
#include <WiFiManager.h>

namespace net {

bool WifiLink::begin(const char* ssid, const char* password) {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.persistent(true);

    const bool haveCompiledCredentials = (ssid != nullptr && ssid[0] != '\0');

    if (haveCompiledCredentials) {
        WiFi.begin(ssid, password);
        // Not waiting here on purpose. loop() runs regardless of association,
        // and the sensors do not care whether the uplink is up yet.
        return WiFi.status() == WL_CONNECTED;
    }

    WiFiManager wm;
    wm.setConfigPortalTimeout(portalTimeoutS_);
    // Without the timeout above, this call never returns on an unprovisioned
    // node and no sensor is ever read. See the header.
    return wm.autoConnect(portalSsid_);
}

void WifiLink::poll(uint32_t now, uint32_t retryIntervalMs) {
    if (connected()) {
        nextRetryAt_ = now + retryIntervalMs;
        return;
    }
    // Rollover-safe, like every other deadline in this firmware.
    if (static_cast<int32_t>(now - nextRetryAt_) < 0) {
        return;
    }
    nextRetryAt_ = now + retryIntervalMs;
    WiFi.reconnect();
}

bool WifiLink::connected() const {
    return WiFi.status() == WL_CONNECTED;
}

int16_t WifiLink::rssi() const {
    return static_cast<int16_t>(WiFi.RSSI());
}

const char* WifiLink::address() const {
    const IPAddress ip = WiFi.localIP();
    snprintf(address_, sizeof(address_), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    return address_;
}

} // namespace net

#endif // ARDUINO
