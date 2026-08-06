// SPDX-License-Identifier: MIT
//
// SoilProbePort — the I/O half of the soil probe driver.
//
// This is the only part of the driver that cannot be unit tested on the host,
// so it is deliberately kept to "set direction, write bytes, wait, read bytes"
// with no decoding logic whatsoever. Everything that could be wrong in an
// interesting way lives in SoilProbe.h/.cpp and is covered by
// test/test_soilprobe — including the turnaround delay, which comes from the
// tested modbus::characterTimeUs() rather than a magic constant here.
//
// THE WIRING THIS DRIVES: a bare MAX485 breakout (RO/RE/DE/DI), so the firmware
// owns bus direction. DE is active-HIGH and RE active-LOW, so tying them
// together lets one GPIO do both jobs. Grounding RE instead also works and is
// what the bench rig does; the receiver then stays on through transmit and the
// reply arrives behind an echo of our own request, which decode() resyncs past.
//
// The whole file compiles to nothing when ARDUINO is not defined, which is what
// keeps `pio test -e native` buildable.

#ifndef AGROSENSOR_SOIL_PROBE_PORT_H
#define AGROSENSOR_SOIL_PROBE_PORT_H

#if defined(ARDUINO)

#include <Arduino.h>

#include "SoilProbe.h"

namespace soil {

/// Default reply window. The probe answers in well under a second, but the
/// transceiver and SoftwareSerial add latency, so allow a full second rather
/// than tight-polling available() and giving up early.
constexpr uint32_t kDefaultTimeoutMs = 1000;

/// Passed as `deRePin` when the module handles direction itself (auto-flow).
constexpr int8_t kNoDeRePin = -1;

class Port {
  public:
    /// `stream` is any Stream — SoftwareSerial in the field, HardwareSerial on
    /// the bench. Taking Stream rather than a concrete type means the wiring
    /// decision lives in main.cpp, not in the driver.
    ///
    /// `deRePin` drives the MAX485's tied DE/RE lines: HIGH to transmit, LOW to
    /// receive. Pass kNoDeRePin for an auto-flow module that handles direction
    /// itself.
    ///
    /// `baud` is only used to compute the direction-release guard — the port
    /// never opens the stream, it just needs to know how long a byte takes.
    explicit Port(Stream& stream, uint8_t address = kDefaultAddress,
                  int8_t deRePin = kNoDeRePin, uint32_t baud = kBaud)
        : stream_(stream), address_(address), deRePin_(deRePin), baud_(baud) {}

    /// Configures the direction pin. Call once from setup(), after the stream
    /// is open. Safe to call when no pin is configured.
    void begin();

    /// Writes per-soil NPK coefficients into the probe.
    ///
    /// ⚠ Two warnings, both load-bearing:
    ///
    ///   1. kNpkCoefficientRegister is UNVERIFIED. Confirm it against the real
    ///      device before calling this. The probe's N/P/K registers are
    ///      read/write, so a misplaced write is silent and not undoable.
    ///   2. This is an ALTERNATIVE to the host-side fit in lib/Calibration, not
    ///      an addition to it. Applying both scales the correlation twice.
    ///
    /// Nothing in the sampling loop calls this — it is a deliberate,
    /// operator-driven action. Returns the typed reason on failure.
    modbus::Error writeCoefficients(float nitrogen, float phosphorus, float potassium,
                                    uint32_t timeoutMs = kDefaultTimeoutMs);

    /// Sends one read request and decodes the reply.
    ///
    /// Always returns a Reading; check `.valid` and `.error`. A timeout yields
    /// Error::TooShort, which the caller can distinguish from a corrupt frame
    /// (Error::CrcMismatch) — those two have very different causes: the first
    /// is usually wiring, baud or address, the second is bus noise.
    Reading poll(uint32_t timeoutMs = kDefaultTimeoutMs);

    uint8_t address() const { return address_; }

  private:
    /// Enables the driver and disables the receiver, or does nothing when no
    /// direction pin is configured.
    void transmitMode();

    /// Returns to receive. Waits one character time first: releasing the driver
    /// before the final stop bit has left the shift register truncates the
    /// request on the wire while this code sees a clean send. Busy-waits on
    /// micros() with yield() — never delay(), which starves the SDK.
    void receiveMode();

    Stream& stream_;
    uint8_t address_;
    int8_t deRePin_;
    uint32_t baud_;
};

} // namespace soil

#endif // ARDUINO
#endif // AGROSENSOR_SOIL_PROBE_PORT_H
