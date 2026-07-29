// SPDX-License-Identifier: MIT
//
// SoilProbe — 7-in-1 RS485 soil probe (Modbus RTU slave).
//
// Bus settings are fixed by the device: 4800 baud, 8N1, default slave address
// 0x01. Note 4800 — NOT the 9600 used by the 4-in-1 water board. Mismatched
// baud is the most common cause of "the probe doesn't respond".
//
// Register map (function 0x03, read 7 registers from 0x0000):
//
//   0x0000  moisture       /10  -> %
//   0x0001  temperature    /10  -> °C   *** SIGNED, two's complement ***
//   0x0002  conductivity        -> µS/cm
//   0x0003  pH             /10  -> pH   (device range is only 3–9)
//   0x0004  nitrogen            -> mg/kg  (EC-derived estimate)
//   0x0005  phosphorus          -> mg/kg  (EC-derived estimate)
//   0x0006  potassium           -> mg/kg  (EC-derived estimate)
//
// Registers 0x0007 (salinity) and 0x0008 (TDS) exist but the manual marks them
// "for reference only", so salinity here is derived from EC instead.
//
// READ THIS BEFORE TRUSTING N/P/K: the probe has no chemistry that isolates
// nitrogen, phosphorus or potassium. It measures bulk conductivity and
// back-calculates all three from it via a linear fit. Until per-soil
// coefficients are written to the device's IEEE-754 coefficient registers, N,
// P and K are one EC measurement wearing three scaling factors. Useful for
// relative trends in your own field; not lab-grade absolute values. This is
// why every reading carries `npkEstimated`.
//
// See docs/hardware/npk-7in1-probe.md and docs/modules/SoilProbe.md.

#ifndef AGROSENSOR_SOIL_PROBE_H
#define AGROSENSOR_SOIL_PROBE_H

#include <stddef.h>
#include <stdint.h>

#include "ModbusFrame.h"

namespace soil {

/// Fixed bus parameters for this device.
constexpr uint32_t kBaud = 4800;
constexpr uint8_t kDefaultAddress = 0x01;

/// First register and how many we read in one transaction.
constexpr uint16_t kStartRegister = 0x0000;
constexpr uint16_t kRegisterCount = 7;

/// Expected response length: 3 header + 14 data + 2 CRC = 19 bytes.
constexpr size_t kResponseLen = modbus::responseLen(kRegisterCount);

/// The device's real pH window. Outside this, the number is not trustworthy
/// even though the register will happily report it.
constexpr float kPhMin = 3.0f;
constexpr float kPhMax = 9.0f;

/// Zero-based register indices within the response payload.
enum RegisterIndex : size_t {
    kIdxMoisture = 0,
    kIdxTemperature = 1,
    kIdxConductivity = 2,
    kIdxPh = 3,
    kIdxNitrogen = 4,
    kIdxPhosphorus = 5,
    kIdxPotassium = 6,
};

struct Reading {
    float moisture = 0.0f;     ///< % volumetric water content
    float temperature = 0.0f;  ///< °C, may be negative
    float conductivity = 0.0f; ///< µS/cm
    float salinity = 0.0f;     ///< dS/m, derived: µS/cm / 1000
    float ph = 0.0f;           ///< pH, device range 3–9

    uint16_t nitrogen = 0;   ///< mg/kg, EC-derived
    uint16_t phosphorus = 0; ///< mg/kg, EC-derived
    uint16_t potassium = 0;  ///< mg/kg, EC-derived

    /// Always true until per-soil coefficients are written to the probe.
    /// Propagates into the telemetry payload's `quality` block so nothing
    /// downstream mistakes these for measured values.
    bool npkEstimated = true;

    /// False when pH fell outside the device's real 3–9 window. The reading is
    /// still `valid` — the probe answered correctly — but treat pH as suspect.
    bool phInRange = false;

    /// True when conductivity is zero, which collapses all three NPK values to
    /// zero. This is EXPECTED in dry soil, not a fault: no moisture means no
    /// ion conduction means no EC. Callers must not raise a sensor-failure
    /// alert on it. Exposed so they can tell "dry" from "broken".
    bool likelyDry = false;

    /// True only when the frame passed every structural and CRC check.
    bool valid = false;

    /// Why the frame was rejected. Error::None when valid.
    modbus::Error error = modbus::Error::TooShort;
};

/// Decodes a raw Modbus response into engineering units.
///
/// Pure function over bytes — no serial port, no Arduino.h, no globals. This
/// is deliberate: protocol decoding is where this firmware is most likely to
/// break, and it is the part that is most painful to debug on-target. Keeping
/// it pure means every case (negative temperature, dry soil, corrupt CRC,
/// truncated frame) is reproducible on the host from a captured fixture.
///
/// A frame that fails verification yields `valid == false` and a zeroed
/// reading. It never returns partially-decoded data, because a plausible wrong
/// number is worse than a detected error.
Reading decode(const uint8_t* frame, size_t len, uint8_t expectedAddr = kDefaultAddress);

/// Builds the poll request. Thin wrapper over modbus::buildReadRequest that
/// pins the register window, so callers cannot ask for the wrong range.
/// For address 0x01 this produces exactly: 01 03 00 00 00 07 04 08
size_t buildRequest(uint8_t* out, size_t outCap, uint8_t addr = kDefaultAddress);

} // namespace soil

#endif // AGROSENSOR_SOIL_PROBE_H
