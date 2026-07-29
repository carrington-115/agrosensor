// SPDX-License-Identifier: MIT

#include "SoilProbe.h"

namespace soil {

size_t buildRequest(uint8_t* out, size_t outCap, uint8_t addr) {
    return modbus::buildReadRequest(out, outCap, addr, kStartRegister, kRegisterCount);
}

Reading decode(const uint8_t* frame, size_t len, uint8_t expectedAddr) {
    Reading r;

    r.error = modbus::verifyResponse(frame, len, expectedAddr, kRegisterCount);
    if (r.error != modbus::Error::None) {
        // Leave every field at its default. Callers get zeros AND valid ==
        // false, so a caller that forgets to check `valid` reads implausible
        // zeros rather than convincing garbage.
        return r;
    }

    r.moisture = static_cast<float>(modbus::registerU16(frame, kIdxMoisture)) / 10.0f;

    // Signed, not unsigned. The vendor's own Arduino and Python samples read
    // this register into an unsigned value, so below 0 °C they report ~6549
    // instead of a negative temperature. 0xFF9B must decode to -10.1 °C.
    r.temperature = static_cast<float>(modbus::registerI16(frame, kIdxTemperature)) / 10.0f;

    r.conductivity = static_cast<float>(modbus::registerU16(frame, kIdxConductivity));
    r.salinity = r.conductivity / 1000.0f; // µS/cm -> dS/m

    r.ph = static_cast<float>(modbus::registerU16(frame, kIdxPh)) / 10.0f;
    r.phInRange = (r.ph >= kPhMin && r.ph <= kPhMax);

    r.nitrogen = modbus::registerU16(frame, kIdxNitrogen);
    r.phosphorus = modbus::registerU16(frame, kIdxPhosphorus);
    r.potassium = modbus::registerU16(frame, kIdxPotassium);

    // NPK stays flagged as estimated until per-soil coefficients are written to
    // the probe. See the header comment and docs/hardware/calibration.md.
    r.npkEstimated = true;

    // Zero conductivity means no ion path, which zeroes the derived NPK. That
    // is dry soil behaving normally, so the frame stays valid and we hand the
    // caller a flag instead of an error.
    r.likelyDry = (r.conductivity == 0.0f);

    r.valid = true;
    return r;
}

} // namespace soil
