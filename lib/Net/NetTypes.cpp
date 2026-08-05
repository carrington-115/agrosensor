// SPDX-License-Identifier: MIT

#include "NetTypes.h"

namespace net {

const char* errorName(PublishError e) {
    switch (e) {
        case PublishError::None:          return "ok";
        case PublishError::NotConfigured: return "not-configured";
        case PublishError::Offline:       return "offline";
        case PublishError::Transport:     return "transport";
        case PublishError::Timeout:       return "timeout";
        case PublishError::Rejected:      return "rejected";
        case PublishError::ServerError:   return "server-error";
        case PublishError::TooLarge:      return "too-large";
    }
    return "unknown";
}

PublishError classifyStatus(int httpCode) {
    // ESP8266HTTPClient reports client-side failures as negative codes. -11 is
    // HTTPC_ERROR_READ_TIMEOUT, kept separate because "connected but the server
    // never answered" and "could not connect at all" point at different things
    // in the field: the first is a struggling endpoint, the second is DNS, the
    // AP, or a wrong URL. The number is hardcoded rather than including the
    // Arduino header, which would make this file untestable on the host.
    if (httpCode == -11) {
        return PublishError::Timeout;
    }
    if (httpCode < 0) {
        return PublishError::Transport;
    }
    if (httpCode >= 200 && httpCode <= 299) {
        return PublishError::None;
    }

    // Retryable despite living in the 4xx range: both mean "come back later",
    // not "this payload is wrong".
    if (httpCode == 408 || httpCode == 429) {
        return PublishError::ServerError;
    }

    if (httpCode >= 400 && httpCode <= 499) {
        return PublishError::Rejected;
    }
    if (httpCode >= 500 && httpCode <= 599) {
        return PublishError::ServerError;
    }

    // 1xx and 3xx: we do not follow redirects and have no use for a
    // continuation. Treat as transport rather than pretending to understand.
    return PublishError::Transport;
}

bool epochIsPlausible(uint32_t epoch) {
    return epoch >= kMinPlausibleEpoch;
}

bool retryable(PublishError e) {
    switch (e) {
        case PublishError::Offline:
        case PublishError::Transport:
        case PublishError::Timeout:
        case PublishError::ServerError:
            return true;

        // None needs no retry. The rest are permanent for this payload:
        // resending an identical body to a server that already refused it, or
        // one we have no address for, only burns spool slots that a later
        // reading will need.
        case PublishError::None:
        case PublishError::NotConfigured:
        case PublishError::Rejected:
        case PublishError::TooLarge:
            return false;
    }
    return false;
}

} // namespace net
