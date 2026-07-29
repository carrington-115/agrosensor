// SPDX-License-Identifier: MIT
//
// Host-side tests for lib/ModbusFrame. Run with: pio test -e native

#include <unity.h>

#include <string.h>

#include "ModbusFrame.h"

void setUp(void) {}
void tearDown(void) {}

// ---------------------------------------------------------------------------
// CRC-16
// ---------------------------------------------------------------------------

// The anchor test for this whole module. The soil probe's manual documents the
// complete request frame `01 03 00 00 00 07 04 08`, so the CRC of the first six
// bytes must be 0x0804 — transmitted low byte first as 04 08. If this passes,
// both the polynomial and the byte order are right, and every other frame the
// tests build with crc16() can be trusted.
void test_crc16_matches_vendor_documented_frame(void) {
    const uint8_t req[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x07};
    TEST_ASSERT_EQUAL_HEX16(0x0804, modbus::crc16(req, sizeof(req)));
}

void test_crc16_empty_buffer_is_init_value(void) {
    const uint8_t dummy = 0;
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, modbus::crc16(&dummy, 0));
}

void test_crc16_null_buffer_does_not_crash(void) {
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, modbus::crc16(nullptr, 8));
}

void test_crc16_detects_single_bit_flip(void) {
    const uint8_t a[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x07};
    const uint8_t b[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x06}; // one bit differs
    TEST_ASSERT_NOT_EQUAL(modbus::crc16(a, sizeof(a)), modbus::crc16(b, sizeof(b)));
}

// ---------------------------------------------------------------------------
// Request construction
// ---------------------------------------------------------------------------

void test_build_read_request_exact_bytes(void) {
    uint8_t out[modbus::kRequestLen] = {0};
    const size_t n = modbus::buildReadRequest(out, sizeof(out), 0x01, 0x0000, 7);

    TEST_ASSERT_EQUAL_size_t(modbus::kRequestLen, n);

    const uint8_t expected[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x07, 0x04, 0x08};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, out, sizeof(expected));
}

void test_build_read_request_rejects_small_buffer(void) {
    uint8_t out[4] = {0};
    TEST_ASSERT_EQUAL_size_t(0, modbus::buildReadRequest(out, sizeof(out), 0x01, 0, 7));
}

void test_build_read_request_rejects_null(void) {
    TEST_ASSERT_EQUAL_size_t(0, modbus::buildReadRequest(nullptr, 8, 0x01, 0, 7));
}

void test_build_read_request_encodes_register_big_endian(void) {
    uint8_t out[modbus::kRequestLen] = {0};
    modbus::buildReadRequest(out, sizeof(out), 0x02, 0x07D0, 1);
    TEST_ASSERT_EQUAL_HEX8(0x02, out[0]);
    TEST_ASSERT_EQUAL_HEX8(0x07, out[2]); // register high byte
    TEST_ASSERT_EQUAL_HEX8(0xD0, out[3]); // register low byte
}

// ---------------------------------------------------------------------------
// Response validation
// ---------------------------------------------------------------------------

namespace {

/// Writes a correct CRC over the first len-2 bytes.
void finalize(uint8_t* f, size_t len) {
    const uint16_t crc = modbus::crc16(f, len - 2);
    f[len - 2] = static_cast<uint8_t>(crc & 0xFF);
    f[len - 1] = static_cast<uint8_t>(crc >> 8);
}

/// Builds a well-formed 19-byte, 7-register response carrying `regs`.
void buildResponse(uint8_t* out, const uint16_t regs[7], uint8_t addr = 0x01) {
    out[0] = addr;
    out[1] = 0x03;
    out[2] = 14;
    for (size_t i = 0; i < 7; ++i) {
        out[3 + 2 * i] = static_cast<uint8_t>(regs[i] >> 8);
        out[4 + 2 * i] = static_cast<uint8_t>(regs[i] & 0xFF);
    }
    finalize(out, 19);
}

const uint16_t kSampleRegs[7] = {425, 248, 380, 68, 95, 52, 210};

} // namespace

void test_verify_accepts_well_formed_response(void) {
    uint8_t f[19];
    buildResponse(f, kSampleRegs);
    TEST_ASSERT_EQUAL(modbus::Error::None, modbus::verifyResponse(f, sizeof(f), 0x01, 7));
}

void test_verify_rejects_bad_crc(void) {
    uint8_t f[19];
    buildResponse(f, kSampleRegs);
    f[10] ^= 0x01; // corrupt a payload byte, leave the CRC field alone
    TEST_ASSERT_EQUAL(modbus::Error::CrcMismatch,
                      modbus::verifyResponse(f, sizeof(f), 0x01, 7));
}

void test_verify_rejects_truncated_frame(void) {
    uint8_t f[19];
    buildResponse(f, kSampleRegs);
    // Structurally the frame is fine, we just did not receive all of it.
    TEST_ASSERT_NOT_EQUAL(modbus::Error::None, modbus::verifyResponse(f, 12, 0x01, 7));
}

void test_verify_rejects_empty_and_null(void) {
    uint8_t f[19];
    buildResponse(f, kSampleRegs);
    TEST_ASSERT_EQUAL(modbus::Error::TooShort, modbus::verifyResponse(f, 0, 0x01, 7));
    TEST_ASSERT_EQUAL(modbus::Error::TooShort, modbus::verifyResponse(nullptr, 19, 0x01, 7));
}

void test_verify_rejects_wrong_address(void) {
    uint8_t f[19];
    buildResponse(f, kSampleRegs, 0x02);
    TEST_ASSERT_EQUAL(modbus::Error::AddressMismatch,
                      modbus::verifyResponse(f, sizeof(f), 0x01, 7));
}

void test_verify_broadcast_accepts_any_address(void) {
    uint8_t f[19];
    buildResponse(f, kSampleRegs, 0x09);
    TEST_ASSERT_EQUAL(modbus::Error::None,
                      modbus::verifyResponse(f, sizeof(f), modbus::kAddrBroadcast, 7));
}

void test_verify_rejects_wrong_function(void) {
    uint8_t f[19];
    buildResponse(f, kSampleRegs);
    f[1] = 0x04; // read input registers, not what we asked for
    finalize(f, sizeof(f));
    TEST_ASSERT_EQUAL(modbus::Error::FunctionMismatch,
                      modbus::verifyResponse(f, sizeof(f), 0x01, 7));
}

void test_verify_rejects_byte_count_mismatch(void) {
    uint8_t f[19];
    buildResponse(f, kSampleRegs);
    f[2] = 12; // header claims 6 registers, frame carries 7
    finalize(f, sizeof(f));
    TEST_ASSERT_EQUAL(modbus::Error::ByteCountMismatch,
                      modbus::verifyResponse(f, sizeof(f), 0x01, 7));
}

// An exception response is only 5 bytes, so if the length rule were checked
// first this well-formed rejection would surface as a confusing
// LengthMismatch instead of the actual reason.
void test_verify_reports_exception_not_length_error(void) {
    uint8_t f[5] = {0x01, 0x83, 0x02, 0x00, 0x00}; // 0x02 = illegal data address
    finalize(f, sizeof(f));
    TEST_ASSERT_EQUAL(modbus::Error::Exception, modbus::verifyResponse(f, sizeof(f), 0x01, 7));
    TEST_ASSERT_EQUAL_HEX8(0x02, modbus::exceptionCode(f, sizeof(f)));
}

void test_verify_corrupt_exception_reports_crc_not_exception(void) {
    uint8_t f[5] = {0x01, 0x83, 0x02, 0x00, 0x00};
    finalize(f, sizeof(f));
    f[2] = 0x03; // change the code without fixing the CRC
    TEST_ASSERT_EQUAL(modbus::Error::CrcMismatch,
                      modbus::verifyResponse(f, sizeof(f), 0x01, 7));
}

// ---------------------------------------------------------------------------
// Register extraction
// ---------------------------------------------------------------------------

void test_register_u16_reads_big_endian(void) {
    uint8_t f[19];
    buildResponse(f, kSampleRegs);
    TEST_ASSERT_EQUAL_UINT16(425, modbus::registerU16(f, 0));
    TEST_ASSERT_EQUAL_UINT16(248, modbus::registerU16(f, 1));
    TEST_ASSERT_EQUAL_UINT16(210, modbus::registerU16(f, 6));
}

void test_register_i16_sign_extends(void) {
    uint16_t regs[7] = {0, 0xFF9B, 0, 0, 0, 0, 0};
    uint8_t f[19];
    buildResponse(f, regs);
    TEST_ASSERT_EQUAL_INT16(-101, modbus::registerI16(f, 1));
    TEST_ASSERT_EQUAL_UINT16(0xFF9B, modbus::registerU16(f, 1));
}

void test_error_name_never_null(void) {
    TEST_ASSERT_NOT_NULL(modbus::errorName(modbus::Error::None));
    TEST_ASSERT_NOT_NULL(modbus::errorName(modbus::Error::CrcMismatch));
    TEST_ASSERT_NOT_NULL(modbus::errorName(static_cast<modbus::Error>(99)));
}

int main(int, char**) {
    UNITY_BEGIN();

    RUN_TEST(test_crc16_matches_vendor_documented_frame);
    RUN_TEST(test_crc16_empty_buffer_is_init_value);
    RUN_TEST(test_crc16_null_buffer_does_not_crash);
    RUN_TEST(test_crc16_detects_single_bit_flip);

    RUN_TEST(test_build_read_request_exact_bytes);
    RUN_TEST(test_build_read_request_rejects_small_buffer);
    RUN_TEST(test_build_read_request_rejects_null);
    RUN_TEST(test_build_read_request_encodes_register_big_endian);

    RUN_TEST(test_verify_accepts_well_formed_response);
    RUN_TEST(test_verify_rejects_bad_crc);
    RUN_TEST(test_verify_rejects_truncated_frame);
    RUN_TEST(test_verify_rejects_empty_and_null);
    RUN_TEST(test_verify_rejects_wrong_address);
    RUN_TEST(test_verify_broadcast_accepts_any_address);
    RUN_TEST(test_verify_rejects_wrong_function);
    RUN_TEST(test_verify_rejects_byte_count_mismatch);
    RUN_TEST(test_verify_reports_exception_not_length_error);
    RUN_TEST(test_verify_corrupt_exception_reports_crc_not_exception);

    RUN_TEST(test_register_u16_reads_big_endian);
    RUN_TEST(test_register_i16_sign_extends);
    RUN_TEST(test_error_name_never_null);

    return UNITY_END();
}
