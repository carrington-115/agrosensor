// SPDX-License-Identifier: MIT
//
// ModbusFrame — Modbus RTU frame construction and validation.
//
// Pure logic: no Arduino.h, no serial port, no global state. Every function
// here operates on a caller-supplied byte buffer, which is what lets this
// module be tested on the host with `pio test -e native`.
//
// Frame layouts (Modbus RTU, big-endian registers, CRC low byte FIRST):
//
//   Request  (function 0x03, read holding registers), 8 bytes:
//     [addr][0x03][reg-hi][reg-lo][count-hi][count-lo][crc-lo][crc-hi]
//
//   Response (function 0x03), 3 + 2*count + 2 bytes:
//     [addr][0x03][byte-count][data...][crc-lo][crc-hi]
//
//   Exception response, 5 bytes:
//     [addr][func|0x80][exception-code][crc-lo][crc-hi]
//
// See docs/modules/ModbusFrame.md.

#ifndef AGROSENSOR_MODBUS_FRAME_H
#define AGROSENSOR_MODBUS_FRAME_H

#include <stddef.h>
#include <stdint.h>

namespace modbus {

/// Function code for "read holding registers" — the only one this node uses.
constexpr uint8_t kFuncReadHolding = 0x03;

/// Modbus broadcast address. Useful for reaching a probe whose address is
/// unknown, but only when it is the sole device on the bus.
constexpr uint8_t kAddrBroadcast = 0xFF;

/// Bytes in a function-0x03 request frame.
constexpr size_t kRequestLen = 8;

/// Bytes in a function-0x03 response carrying `regCount` registers.
constexpr size_t responseLen(size_t regCount) { return 3 + 2 * regCount + 2; }

/// Why a response was rejected. Deliberately an enum rather than a bare bool:
/// "no reading" and "wrong reading" have very different diagnostics, and a
/// magic -1 return would hide both.
enum class Error : uint8_t {
    None = 0,
    TooShort,        ///< fewer bytes than the smallest legal frame
    LengthMismatch,  ///< length disagrees with the expected register count
    AddressMismatch, ///< reply came from a different slave
    FunctionMismatch,///< reply is not the function we asked for
    Exception,       ///< slave returned func|0x80 with an exception code
    ByteCountMismatch,///< header byte-count field disagrees with frame length
    CrcMismatch,     ///< CRC-16 failed — frame is corrupt, discard it
};

/// Human-readable name for logging. Returns a static string, never null.
const char* errorName(Error e);

/// Modbus CRC-16: reflected polynomial 0xA001, initial value 0xFFFF.
///
/// Returns the CRC as a 16-bit value. Note that on the wire it is transmitted
/// LOW BYTE FIRST, so `crc & 0xFF` precedes `crc >> 8`.
uint16_t crc16(const uint8_t* buf, size_t len);

/// Builds a function-0x03 read request into `out`.
///
/// Returns the number of bytes written (always kRequestLen), or 0 if `out` is
/// null or `outCap` is too small. Never writes past `outCap`.
size_t buildReadRequest(uint8_t* out, size_t outCap, uint8_t addr, uint16_t startReg,
                        uint16_t regCount);

/// Validates a function-0x03 response against what we asked for.
///
/// Checks, in order: minimum length, exception flag, address, function,
/// byte-count field, total length, then CRC. Order matters — an exception
/// response is 5 bytes and would otherwise trip the length check first,
/// reporting a confusing error for a perfectly well-formed rejection.
///
/// `expectedRegCount` is the register count from the request.
Error verifyResponse(const uint8_t* frame, size_t len, uint8_t expectedAddr,
                     uint16_t expectedRegCount);

/// Reads big-endian register `index` from a verified response frame.
/// `index` is zero-based from the first register, not a byte offset.
uint16_t registerU16(const uint8_t* frame, size_t index);

/// As registerU16, but reinterpreted as two's-complement signed.
///
/// Required for the soil probe's temperature register: below 0 °C it sends
/// two's complement (0xFF9B = -10.1 °C), and reading it unsigned yields a
/// plausible-looking ~6549 instead. See docs/hardware/npk-7in1-probe.md.
int16_t registerI16(const uint8_t* frame, size_t index);

/// Exception code from an exception response. Undefined unless verifyResponse
/// returned Error::Exception.
uint8_t exceptionCode(const uint8_t* frame, size_t len);

} // namespace modbus

#endif // AGROSENSOR_MODBUS_FRAME_H
