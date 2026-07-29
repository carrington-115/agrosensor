// SPDX-License-Identifier: MIT

#include "SoilProbePort.h"

#if defined(ARDUINO)

namespace soil {

Reading Port::poll(uint32_t timeoutMs) {
    // Drop anything left over from a previous transaction or from line noise.
    // Without this, a stale byte shifts the whole frame and every subsequent
    // read fails CRC for no visible reason.
    while (stream_.available() > 0) {
        (void)stream_.read();
    }

    uint8_t request[modbus::kRequestLen];
    const size_t reqLen = buildRequest(request, sizeof(request), address_);
    if (reqLen == 0) {
        Reading r;
        r.error = modbus::Error::TooShort;
        return r;
    }

    stream_.write(request, reqLen);
    stream_.flush(); // block until the request is actually on the wire

    uint8_t response[kResponseLen] = {0};
    size_t got = 0;
    const uint32_t deadline = millis() + timeoutMs;

    while (got < kResponseLen && static_cast<int32_t>(deadline - millis()) > 0) {
        const int b = stream_.read();
        if (b < 0) {
            yield(); // keep the WiFi stack serviced; never delay() here
            continue;
        }
        response[got++] = static_cast<uint8_t>(b);
    }

    return decode(response, got, address_);
}

} // namespace soil

#endif // ARDUINO
