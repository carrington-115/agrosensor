// SPDX-License-Identifier: MIT

#include "ModbusFrame.h"

namespace modbus {

namespace {
/// Data bytes start after [addr][func][byte-count].
constexpr size_t kDataOffset = 3;
/// Smallest legal frame is an exception response: addr, func, code, crc-lo, crc-hi.
constexpr size_t kMinFrameLen = 5;
} // namespace

const char* errorName(Error e) {
    switch (e) {
        case Error::None:              return "ok";
        case Error::TooShort:          return "too-short";
        case Error::LengthMismatch:    return "length-mismatch";
        case Error::AddressMismatch:   return "address-mismatch";
        case Error::FunctionMismatch:  return "function-mismatch";
        case Error::Exception:         return "modbus-exception";
        case Error::ByteCountMismatch: return "byte-count-mismatch";
        case Error::CrcMismatch:       return "crc-mismatch";
    }
    return "unknown";
}

uint16_t crc16(const uint8_t* buf, size_t len) {
    if (buf == nullptr) {
        return 0xFFFF;
    }
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; ++i) {
        crc ^= static_cast<uint16_t>(buf[i]);
        for (uint8_t bit = 0; bit < 8; ++bit) {
            if (crc & 0x0001) {
                crc = static_cast<uint16_t>((crc >> 1) ^ 0xA001);
            } else {
                crc = static_cast<uint16_t>(crc >> 1);
            }
        }
    }
    return crc;
}

size_t buildReadRequest(uint8_t* out, size_t outCap, uint8_t addr, uint16_t startReg,
                        uint16_t regCount) {
    if (out == nullptr || outCap < kRequestLen) {
        return 0;
    }
    out[0] = addr;
    out[1] = kFuncReadHolding;
    out[2] = static_cast<uint8_t>(startReg >> 8);
    out[3] = static_cast<uint8_t>(startReg & 0xFF);
    out[4] = static_cast<uint8_t>(regCount >> 8);
    out[5] = static_cast<uint8_t>(regCount & 0xFF);

    const uint16_t crc = crc16(out, 6);
    out[6] = static_cast<uint8_t>(crc & 0xFF); // low byte first on the wire
    out[7] = static_cast<uint8_t>(crc >> 8);
    return kRequestLen;
}

Error verifyResponse(const uint8_t* frame, size_t len, uint8_t expectedAddr,
                     uint16_t expectedRegCount) {
    if (frame == nullptr || len < kMinFrameLen) {
        return Error::TooShort;
    }

    // CRC first for exception frames, so we never interpret an exception code
    // out of a corrupt buffer.
    const bool crcOk = [&]() {
        const uint16_t got = static_cast<uint16_t>(frame[len - 2]) |
                             static_cast<uint16_t>(frame[len - 1]) << 8;
        return crc16(frame, len - 2) == got;
    }();

    if (frame[0] != expectedAddr && expectedAddr != kAddrBroadcast) {
        return crcOk ? Error::AddressMismatch : Error::CrcMismatch;
    }

    // Exception responses are legal, well-formed replies that happen to carry
    // bad news. Check before the length rules, since they are only 5 bytes.
    if (frame[1] == (kFuncReadHolding | 0x80)) {
        return crcOk ? Error::Exception : Error::CrcMismatch;
    }

    if (frame[1] != kFuncReadHolding) {
        return crcOk ? Error::FunctionMismatch : Error::CrcMismatch;
    }

    const size_t expectedLen = responseLen(expectedRegCount);
    if (len != expectedLen) {
        return crcOk ? Error::LengthMismatch : Error::CrcMismatch;
    }

    if (frame[2] != static_cast<uint8_t>(2 * expectedRegCount)) {
        return crcOk ? Error::ByteCountMismatch : Error::CrcMismatch;
    }

    // CRC last in the reported-error ordering: a frame that is structurally
    // wrong AND corrupt is more usefully reported as corrupt, but a frame that
    // is structurally right and corrupt must never yield a reading.
    return crcOk ? Error::None : Error::CrcMismatch;
}

uint16_t registerU16(const uint8_t* frame, size_t index) {
    if (frame == nullptr) {
        return 0;
    }
    const size_t off = kDataOffset + 2 * index;
    return static_cast<uint16_t>(static_cast<uint16_t>(frame[off]) << 8 | frame[off + 1]);
}

int16_t registerI16(const uint8_t* frame, size_t index) {
    return static_cast<int16_t>(registerU16(frame, index));
}

uint8_t exceptionCode(const uint8_t* frame, size_t len) {
    if (frame == nullptr || len < kMinFrameLen) {
        return 0;
    }
    return frame[2];
}

} // namespace modbus
