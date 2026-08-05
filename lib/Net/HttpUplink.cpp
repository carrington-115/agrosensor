// SPDX-License-Identifier: MIT

#include "HttpUplink.h"

#if defined(ARDUINO)

#include <ESP8266HTTPClient.h>
#include <ESP8266WiFi.h>

namespace net {

PublishResult HttpUplink::publish(const char* json, size_t len) {
    PublishResult result;

    if (json == nullptr || url_ == nullptr || url_[0] == '\0' || token_ == nullptr ||
        token_[0] == '\0') {
        result.error = PublishError::NotConfigured;
        return result;
    }
    if (!online()) {
        result.error = PublishError::Offline;
        return result;
    }

    WiFiClient client;
    HTTPClient http;

    if (!http.begin(client, url_)) {
        result.error = PublishError::Transport;
        return result;
    }

    http.setTimeout(timeoutMs_);
    http.addHeader("Content-Type", "application/json");
    http.addHeader(kTokenHeader, token_);

    const int code = http.POST(reinterpret_cast<const uint8_t*>(json), len);
    http.end();

    result.status = code;
    result.error = classifyStatus(code);
    return result;
}

} // namespace net

#endif // ARDUINO
