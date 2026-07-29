// SPDX-License-Identifier: MIT
//
// SoilProbePort — the I/O half of the soil probe driver.
//
// This is the only part of the driver that cannot be unit tested on the host,
// so it is deliberately kept to "write bytes, wait, read bytes" with no
// decoding logic whatsoever. Everything that could be wrong in an interesting
// way lives in SoilProbe.h/.cpp and is covered by test/test_soilprobe.
//
// The whole file compiles to nothing when ARDUINO is not defined, which is what
// keeps `pio test -e native` buildable.

#ifndef AGROSENSOR_SOIL_PROBE_PORT_H
#define AGROSENSOR_SOIL_PROBE_PORT_H

#if defined(ARDUINO)

#include <Arduino.h>

#include "SoilProbe.h"

namespace soil {

/// Default reply window. The probe answers in well under a second, but RS485
/// converters and SoftwareSerial add latency, so allow a full second rather
/// than tight-polling available() and giving up early.
constexpr uint32_t kDefaultTimeoutMs = 1000;

class Port {
  public:
    /// `stream` is any Stream — SoftwareSerial in the field, HardwareSerial on
    /// the bench. Taking Stream rather than a concrete type means the wiring
    /// decision lives in main.cpp, not in the driver.
    ///
    /// No DE/RE pin: the supplied RS485<->TTL converter does automatic
    /// direction control. If you ever swap in a bare MAX485 breakout, direction
    /// handling has to be added here — and flipping it before the last byte
    /// clears the shift register will silently truncate the request.
    explicit Port(Stream& stream, uint8_t address = kDefaultAddress)
        : stream_(stream), address_(address) {}

    /// Sends one read request and decodes the reply.
    ///
    /// Always returns a Reading; check `.valid` and `.error`. A timeout yields
    /// Error::TooShort, which the caller can distinguish from a corrupt frame
    /// (Error::CrcMismatch) — those two have very different causes: the first
    /// is usually wiring, baud or address, the second is bus noise.
    Reading poll(uint32_t timeoutMs = kDefaultTimeoutMs);

    uint8_t address() const { return address_; }

  private:
    Stream& stream_;
    uint8_t address_;
};

} // namespace soil

#endif // ARDUINO
#endif // AGROSENSOR_SOIL_PROBE_PORT_H
