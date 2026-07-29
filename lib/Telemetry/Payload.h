// SPDX-License-Identifier: MIT
//
// Payload — builds the telemetry JSON document.
//
// Pure: no Arduino.h, no network, no heap. Writes into a caller-supplied
// buffer, so the whole document can be built and asserted on the host.
//
// Why snprintf rather than ArduinoJson: the payload shape is fixed and small.
// A JSON library would add a dependency, a licence to audit, and a few
// kilobytes of heap churn per publish on a chip where heap is the scarcest
// resource — all to serialise a struct we already know the shape of. The
// tradeoff would flip if the schema became dynamic.
//
// Absent fields are OMITTED rather than emitted as zero. This matters: a node
// whose 4-in-1 board is unplugged must not report pH 0.0, which is a perfectly
// plausible-looking acid reading. The consumer distinguishes "no data" from
// "zero" by the key's absence.
//
// See docs/integration/dashboard-contract.md for the contract and its known
// mismatches with the AgroSmart dashboard.

#ifndef AGROSENSOR_PAYLOAD_H
#define AGROSENSOR_PAYLOAD_H

#include <stddef.h>
#include <stdint.h>

namespace telemetry {

/// Comfortably fits a full document with every field present.
constexpr size_t kMaxJsonLen = 512;

/// Everything one publish cycle knows. Deliberately a flat, neutral struct
/// rather than references to soil::Reading and ph4in1::Reading: keeping
/// Telemetry independent of the drivers means it can be tested without them,
/// and the mapping stays visible in main.cpp instead of hidden in here.
struct Snapshot {
    const char* sensorId = "";
    const char* firmware = "";

    /// Unix epoch seconds. 0 means NTP has not synced, in which case `ts` is
    /// omitted and the server timestamps on arrival.
    uint32_t epoch = 0;

    uint32_t uptimeSeconds = 0;

    int16_t rssi = 0;
    bool hasRssi = false;

    // --- soil probe ---------------------------------------------------------
    float soilTemperature = 0.0f;
    bool hasSoilTemperature = false;
    float moisture = 0.0f;
    bool hasMoisture = false;
    float salinity = 0.0f; ///< dS/m
    bool hasSalinity = false;
    float soilPh = 0.0f;
    bool hasSoilPh = false;

    uint16_t nitrogen = 0;
    uint16_t phosphorus = 0;
    uint16_t potassium = 0;
    bool hasNpk = false;

    // --- 4-in-1 water board -------------------------------------------------
    float waterPh = 0.0f;
    bool hasWaterPh = false;
    float waterTemperature = 0.0f;
    bool hasWaterTemperature = false;
    float light = 0.0f; ///< relative LDR value, NOT calibrated lux
    bool hasLight = false;
    float waterLevel = 0.0f;
    bool hasWaterLevel = false;

    // --- quality flags ------------------------------------------------------
    /// N/P/K are back-calculated from conductivity by the probe, not measured.
    /// Stays true until per-soil coefficients are written to the device.
    bool npkEstimated = true;
    /// Within the probe's post-insertion settling window.
    bool stabilising = false;
    /// Conductivity was zero, which zeroes the derived NPK. Expected in dry
    /// soil — published so the consumer can tell "dry" from "broken".
    bool soilDry = false;
};

/// Serialises `s` into `out` as a JSON object.
///
/// Returns the number of characters written, excluding the terminating NUL, or
/// 0 if the buffer was too small or `out` was null. On failure `out` is left
/// NUL-terminated but its contents are not a complete document — check the
/// return value before sending.
size_t buildJson(char* out, size_t cap, const Snapshot& s);

} // namespace telemetry

#endif // AGROSENSOR_PAYLOAD_H
