// SPDX-License-Identifier: MIT
//
// Host-side tests for lib/SoilProbe. Run with: pio test -e native
//
// These are the highest-value tests in the project: decoding is where this
// firmware is most likely to be wrong, and where being wrong is most dangerous
// because a mis-decoded register still looks like a plausible number.

#include <unity.h>

#include "SoilProbe.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

/// Builds a well-formed 19-byte response carrying `regs`, with a correct CRC.
/// CRC is computed with the same routine the decoder uses, which is safe
/// because test_modbus verifies crc16() independently against the vendor's
/// documented frame.
void buildResponse(uint8_t* out, const uint16_t regs[7], uint8_t addr = 0x01) {
    out[0] = addr;
    out[1] = 0x03;
    out[2] = 14;
    for (size_t i = 0; i < 7; ++i) {
        out[3 + 2 * i] = static_cast<uint8_t>(regs[i] >> 8);
        out[4 + 2 * i] = static_cast<uint8_t>(regs[i] & 0xFF);
    }
    const uint16_t crc = modbus::crc16(out, 17);
    out[17] = static_cast<uint8_t>(crc & 0xFF);
    out[18] = static_cast<uint8_t>(crc >> 8);
}

/// moisture 42.5 %, temp 24.8 °C, EC 380 µS/cm, pH 6.8, N 95, P 52, K 210
const uint16_t kGoodRegs[7] = {425, 248, 380, 68, 95, 52, 210};

soil::Reading decodeRegs(const uint16_t regs[7]) {
    uint8_t f[soil::kResponseLen];
    buildResponse(f, regs);
    return soil::decode(f, sizeof(f));
}

} // namespace

// ---------------------------------------------------------------------------
// Request
// ---------------------------------------------------------------------------

void test_build_request_matches_vendor_frame(void) {
    uint8_t out[modbus::kRequestLen] = {0};
    const size_t n = soil::buildRequest(out, sizeof(out));

    TEST_ASSERT_EQUAL_size_t(modbus::kRequestLen, n);
    const uint8_t expected[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x07, 0x04, 0x08};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, out, sizeof(expected));
}

void test_response_length_is_19(void) {
    TEST_ASSERT_EQUAL_size_t(19, soil::kResponseLen);
}

// ---------------------------------------------------------------------------
// Happy path
// ---------------------------------------------------------------------------

void test_decode_good_frame_engineering_units(void) {
    const soil::Reading r = decodeRegs(kGoodRegs);

    TEST_ASSERT_TRUE(r.valid);
    TEST_ASSERT_EQUAL(modbus::Error::None, r.error);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 42.5f, r.moisture);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 24.8f, r.temperature);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 380.0f, r.conductivity);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 6.8f, r.ph);
    TEST_ASSERT_EQUAL_UINT16(95, r.nitrogen);
    TEST_ASSERT_EQUAL_UINT16(52, r.phosphorus);
    TEST_ASSERT_EQUAL_UINT16(210, r.potassium);
}

// EC arrives in µS/cm but the dashboard wants dS/m, and 1 dS/m = 1000 µS/cm.
void test_salinity_derived_from_conductivity(void) {
    const soil::Reading r = decodeRegs(kGoodRegs);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.38f, r.salinity);
}

// N/P/K are back-calculated from EC by the device, not measured. The flag must
// survive into every reading so nothing downstream treats them as lab values.
void test_npk_always_flagged_estimated(void) {
    const soil::Reading r = decodeRegs(kGoodRegs);
    TEST_ASSERT_TRUE(r.npkEstimated);
}

// ---------------------------------------------------------------------------
// Vendor bug #1: signed temperature
// ---------------------------------------------------------------------------

// REGRESSION. The vendor's own Arduino and Python samples read the temperature
// register into an UNSIGNED 16-bit value. The probe sends two's complement
// below freezing, so 0xFF9B (-101 -> -10.1 °C) decodes as 6549.1 °C in their
// code. If this test ever fails, someone has reintroduced that bug.
void test_negative_temperature_is_sign_extended(void) {
    uint16_t regs[7] = {425, 0xFF9B, 380, 68, 95, 52, 210};
    const soil::Reading r = decodeRegs(regs);

    TEST_ASSERT_TRUE(r.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -10.1f, r.temperature);
    TEST_ASSERT_TRUE(r.temperature < 0.0f); // the assertion the vendor code fails
}

void test_temperature_boundary_zero(void) {
    uint16_t regs[7] = {425, 0x0000, 380, 68, 95, 52, 210};
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, decodeRegs(regs).temperature);
}

void test_temperature_boundary_minus_one_tenth(void) {
    uint16_t regs[7] = {425, 0xFFFF, 380, 68, 95, 52, 210}; // -1 -> -0.1 °C
    TEST_ASSERT_FLOAT_WITHIN(0.01f, -0.1f, decodeRegs(regs).temperature);
}

void test_temperature_boundary_max_positive(void) {
    uint16_t regs[7] = {425, 0x7FFF, 380, 68, 95, 52, 210}; // 32767 -> 3276.7
    TEST_ASSERT_FLOAT_WITHIN(0.1f, 3276.7f, decodeRegs(regs).temperature);
}

void test_temperature_boundary_max_negative(void) {
    uint16_t regs[7] = {425, 0x8000, 380, 68, 95, 52, 210}; // -32768 -> -3276.8
    TEST_ASSERT_FLOAT_WITHIN(0.1f, -3276.8f, decodeRegs(regs).temperature);
}

// ---------------------------------------------------------------------------
// Vendor bug #2: unverified CRC
// ---------------------------------------------------------------------------

// REGRESSION. The vendor's Arduino sample never checks the CRC. RS485 in a wet
// field picks up noise, and an unchecked frame occasionally yields a
// plausible-looking wrong number — far worse than a detected error, because
// nothing downstream can tell it is wrong.
void test_corrupt_frame_yields_no_reading(void) {
    uint8_t f[soil::kResponseLen];
    buildResponse(f, kGoodRegs);
    f[5] ^= 0x01; // flip one bit in the temperature payload

    const soil::Reading r = soil::decode(f, sizeof(f));

    TEST_ASSERT_FALSE(r.valid);
    TEST_ASSERT_EQUAL(modbus::Error::CrcMismatch, r.error);
    // And nothing partially decoded leaked through.
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, r.moisture);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f, r.temperature);
}

void test_truncated_frame_yields_no_reading(void) {
    uint8_t f[soil::kResponseLen];
    buildResponse(f, kGoodRegs);

    const soil::Reading r = soil::decode(f, 12); // reply cut short
    TEST_ASSERT_FALSE(r.valid);
}

// A timeout with zero bytes received. Distinguishable from corruption, which
// matters diagnostically: this means wiring, baud or address; CrcMismatch means
// bus noise.
void test_empty_response_reports_too_short(void) {
    uint8_t f[1] = {0};
    const soil::Reading r = soil::decode(f, 0);
    TEST_ASSERT_FALSE(r.valid);
    TEST_ASSERT_EQUAL(modbus::Error::TooShort, r.error);
}

void test_wrong_address_yields_no_reading(void) {
    uint8_t f[soil::kResponseLen];
    buildResponse(f, kGoodRegs, 0x07);
    const soil::Reading r = soil::decode(f, sizeof(f), 0x01);
    TEST_ASSERT_FALSE(r.valid);
    TEST_ASSERT_EQUAL(modbus::Error::AddressMismatch, r.error);
}

// ---------------------------------------------------------------------------
// Dry soil — expected behaviour, not a fault
// ---------------------------------------------------------------------------

// No moisture means no ion conduction, means EC ~ 0, means the EC-derived NPK
// collapses to zero. This frame is CORRECT and must decode as valid. If it were
// treated as a fault, every node in dry soil would raise a false sensor alarm.
void test_dry_soil_zero_npk_is_valid_not_a_fault(void) {
    uint16_t regs[7] = {0, 248, 0, 68, 0, 0, 0};
    const soil::Reading r = decodeRegs(regs);

    TEST_ASSERT_TRUE(r.valid);
    TEST_ASSERT_EQUAL(modbus::Error::None, r.error);
    TEST_ASSERT_TRUE(r.likelyDry);
    TEST_ASSERT_EQUAL_UINT16(0, r.nitrogen);
    TEST_ASSERT_EQUAL_UINT16(0, r.phosphorus);
    TEST_ASSERT_EQUAL_UINT16(0, r.potassium);
}

void test_wet_soil_is_not_flagged_dry(void) {
    TEST_ASSERT_FALSE(decodeRegs(kGoodRegs).likelyDry);
}

// ---------------------------------------------------------------------------
// pH range
// ---------------------------------------------------------------------------

// The device only measures pH 3–9. It will still report a value outside that
// window, so the reading stays valid but pH is flagged untrustworthy rather
// than silently believed.
void test_ph_below_device_range_is_flagged(void) {
    uint16_t regs[7] = {425, 248, 380, 25, 95, 52, 210}; // pH 2.5
    const soil::Reading r = decodeRegs(regs);
    TEST_ASSERT_TRUE(r.valid);
    TEST_ASSERT_FALSE(r.phInRange);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 2.5f, r.ph);
}

void test_ph_above_device_range_is_flagged(void) {
    uint16_t regs[7] = {425, 248, 380, 95, 95, 52, 210}; // pH 9.5
    const soil::Reading r = decodeRegs(regs);
    TEST_ASSERT_TRUE(r.valid);
    TEST_ASSERT_FALSE(r.phInRange);
}

void test_ph_within_device_range_is_accepted(void) {
    TEST_ASSERT_TRUE(decodeRegs(kGoodRegs).phInRange);
}

void test_ph_at_range_boundaries_is_accepted(void) {
    uint16_t low[7] = {425, 248, 380, 30, 95, 52, 210}; // pH 3.0
    uint16_t high[7] = {425, 248, 380, 90, 95, 52, 210}; // pH 9.0
    TEST_ASSERT_TRUE(decodeRegs(low).phInRange);
    TEST_ASSERT_TRUE(decodeRegs(high).phInRange);
}

int main(int, char**) {
    UNITY_BEGIN();

    RUN_TEST(test_build_request_matches_vendor_frame);
    RUN_TEST(test_response_length_is_19);

    RUN_TEST(test_decode_good_frame_engineering_units);
    RUN_TEST(test_salinity_derived_from_conductivity);
    RUN_TEST(test_npk_always_flagged_estimated);

    RUN_TEST(test_negative_temperature_is_sign_extended);
    RUN_TEST(test_temperature_boundary_zero);
    RUN_TEST(test_temperature_boundary_minus_one_tenth);
    RUN_TEST(test_temperature_boundary_max_positive);
    RUN_TEST(test_temperature_boundary_max_negative);

    RUN_TEST(test_corrupt_frame_yields_no_reading);
    RUN_TEST(test_truncated_frame_yields_no_reading);
    RUN_TEST(test_empty_response_reports_too_short);
    RUN_TEST(test_wrong_address_yields_no_reading);

    RUN_TEST(test_dry_soil_zero_npk_is_valid_not_a_fault);
    RUN_TEST(test_wet_soil_is_not_flagged_dry);

    RUN_TEST(test_ph_below_device_range_is_flagged);
    RUN_TEST(test_ph_above_device_range_is_flagged);
    RUN_TEST(test_ph_within_device_range_is_accepted);
    RUN_TEST(test_ph_at_range_boundaries_is_accepted);

    return UNITY_END();
}
