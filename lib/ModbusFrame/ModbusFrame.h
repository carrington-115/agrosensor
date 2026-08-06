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

/// Function code for "read holding registers".
constexpr uint8_t kFuncReadHolding = 0x03;

/// Function code for "write multiple registers".
///
/// Needed only to push per-soil NPK coefficients into the probe's IEEE-754
/// coefficient registers — step 4 of docs/hardware/calibration.md, which was
/// undocumentable-but-unexecutable until this existed.
constexpr uint8_t kFuncWriteMultiple = 0x10;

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

// ---------------------------------------------------------------------------
// Writing registers (function 0x10)
// ---------------------------------------------------------------------------

/// Bytes in a function-0x10 request carrying `regCount` registers:
/// [addr][0x10][reg-hi][reg-lo][count-hi][count-lo][byte-count][data...][crc x2]
constexpr size_t writeRequestLen(size_t regCount) { return 9 + 2 * regCount; }

/// A function-0x10 response echoes the address, start register and count.
constexpr size_t kWriteResponseLen = 8;

/// Builds a function-0x10 write request into `out`.
///
/// Returns bytes written, or 0 if `out` is null, `regs` is null, `outCap` is
/// too small, or `regCount` is 0.
size_t buildWriteMultiple(uint8_t* out, size_t outCap, uint8_t addr, uint16_t startReg,
                          const uint16_t* regs, uint16_t regCount);

/// Validates a function-0x10 response.
///
/// A conforming slave echoes the start register and count it acted on, so both
/// are checked: a write that silently landed somewhere else is far worse than
/// one that failed, and on a probe whose coefficient registers drive every
/// nutrient reading it would be invisible afterwards.
Error verifyWriteResponse(const uint8_t* frame, size_t len, uint8_t expectedAddr,
                          uint16_t expectedStartReg, uint16_t expectedRegCount);

/// Splits an IEEE-754 single into two registers, HIGH WORD FIRST.
///
/// ⚠ Word order is not fixed by the Modbus spec — it is a per-vendor choice,
/// and both orders are common. High-word-first is the more usual reading of
/// "big-endian", and is what this assumes. The probe's manual does not say.
///
/// VERIFY THIS ON HARDWARE before trusting a written coefficient: write a value,
/// read it back through registersToFloat(), and confirm it round-trips. A
/// swapped pair does not fail loudly — it produces a wildly wrong but perfectly
/// well-formed float, which is exactly the kind of error this codebase tries
/// not to ship. Tracked as S1 in docs/ROADMAP.md.
void floatToRegisters(float value, uint16_t* outHigh, uint16_t* outLow);

/// Inverse of floatToRegisters, same word-order caveat.
float registersToFloat(uint16_t high, uint16_t low);

/// Microseconds one 8N1 character occupies on the wire at `baud`.
///
/// 10 bit-times: 1 start + 8 data + 1 stop. Needed by the RS485 direction
/// guard — a driver released before the final stop bit has left the shift
/// register truncates the request on the wire while the calling code sees a
/// perfectly clean send. That failure is intermittent and looks exactly like a
/// wiring fault, so the delay is computed rather than guessed.
///
/// Returns a large fallback for baud == 0 rather than dividing by zero: too
/// long a guard costs latency, too short corrupts every frame.
uint32_t characterTimeUs(uint32_t baud);

/// Returned by findResponse when the buffer holds no valid response.
constexpr size_t kNotFound = static_cast<size_t>(-1);

/// Finds where a valid function-0x03 response starts inside a buffer that may
/// carry leading bytes we did not ask for.
///
/// This exists because of the RS485 converter. Auto-flow-control RS485<->TTL
/// modules key the bus by sensing the TX line, and some of them present the
/// transmitted bytes back on their own RX. When that happens the buffer holds
/// our own 8-byte request followed by the real 19-byte reply, and decoding from
/// offset 0 fails CRC on every single transaction — a failure that looks
/// exactly like a wiring fault and is intermittent enough to waste a day.
/// See docs/hardware/npk-7in1-probe.md#converter-selection.
///
/// Returns the offset of the first window that passes verifyResponse cleanly,
/// or kNotFound. Only clean frames match: an exception response or a corrupt
/// one is deliberately NOT resynced to, so the caller still reports the precise
/// reason rather than a vague "nothing found". Callers should fall back to
/// verifying from offset 0 to preserve that diagnosis.
size_t findResponse(const uint8_t* buf, size_t len, uint8_t expectedAddr,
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
