// SPDX-License-Identifier: MIT

#include "SoilProbePort.h"

#if defined(ARDUINO)

namespace soil {

void Port::begin() {
    if (deRePin_ < 0) {
        return;
    }
    pinMode(deRePin_, OUTPUT);
    digitalWrite(deRePin_, LOW); // receive is the safe resting state
}

void Port::transmitMode() {
    if (deRePin_ < 0) {
        return;
    }
    digitalWrite(deRePin_, HIGH);
    delayMicroseconds(50); // let the transceiver settle before the first bit
}

void Port::receiveMode() {
    if (deRePin_ < 0) {
        return;
    }

    // Hold the driver until the last byte has fully cleared the wire. The guard
    // is computed from the baud rate rather than guessed, because too short
    // truncates every request and too long only costs microseconds.
    const uint32_t guardUs = modbus::characterTimeUs(baud_);
    const uint32_t start = micros();
    while (micros() - start < guardUs) {
        yield(); // never delay() — the SDK must run to service WiFi
    }

    digitalWrite(deRePin_, LOW);
}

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

    transmitMode();
    stream_.write(request, reqLen);
    stream_.flush(); // block until the request is actually on the wire
    receiveMode();

    // Sized for a converter that echoes the request ahead of the reply. Stopping
    // at kResponseLen would truncate the real frame in that case; decode()
    // resyncs past the echo, but only if the bytes were actually read.
    uint8_t response[kMaxRxLen] = {0};
    size_t got = 0;
    const uint32_t deadline = millis() + timeoutMs;

    while (got < sizeof(response) && static_cast<int32_t>(deadline - millis()) > 0) {
        const int b = stream_.read();
        if (b < 0) {
            yield(); // keep the WiFi stack serviced; never delay() here
            continue;
        }
        response[got++] = static_cast<uint8_t>(b);

        // Stop the moment a complete reply is in, so a non-echoing converter
        // costs exactly what it did before. The predicate is pure and tested.
        if (frameComplete(response, got, address_)) {
            break;
        }
    }

    return decode(response, got, address_);
}

modbus::Error Port::writeCoefficients(float nitrogen, float phosphorus, float potassium,
                                      uint32_t timeoutMs) {
    while (stream_.available() > 0) {
        (void)stream_.read();
    }

    uint8_t request[modbus::writeRequestLen(kCoefficientRegCount)];
    const size_t reqLen =
        buildCoefficientWrite(request, sizeof(request), nitrogen, phosphorus, potassium, address_);
    if (reqLen == 0) {
        return modbus::Error::TooShort;
    }

    transmitMode();
    stream_.write(request, reqLen);
    stream_.flush();
    receiveMode();

    // The echo case applies here too: read enough for the request to come back
    // in front of the 8-byte acknowledgement.
    uint8_t response[modbus::kWriteResponseLen + sizeof(request)] = {0};
    size_t got = 0;
    const uint32_t deadline = millis() + timeoutMs;

    while (got < sizeof(response) && static_cast<int32_t>(deadline - millis()) > 0) {
        const int b = stream_.read();
        if (b < 0) {
            yield();
            continue;
        }
        response[got++] = static_cast<uint8_t>(b);
    }

    // Scan for the acknowledgement rather than assuming it starts at byte 0,
    // for the same reason poll() does.
    for (size_t off = 0; off + modbus::kWriteResponseLen <= got; ++off) {
        const modbus::Error e =
            modbus::verifyWriteResponse(response + off, modbus::kWriteResponseLen, address_,
                                        kNpkCoefficientRegister, kCoefficientRegCount);
        if (e == modbus::Error::None) {
            return e;
        }
    }
    return got == 0 ? modbus::Error::TooShort : modbus::Error::CrcMismatch;
}

} // namespace soil

#endif // ARDUINO
