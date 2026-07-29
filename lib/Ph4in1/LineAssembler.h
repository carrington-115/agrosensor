// SPDX-License-Identifier: MIT
//
// LineAssembler — reassembles line-terminated text from a byte stream.
//
// Pure logic, fixed-capacity, no heap, no Arduino.h. Byte-at-a-time so it does
// not care how the caller's reads happen to be chunked.
//
// This exists because serial data does not arrive in tidy units. A 30-byte
// sensor line routinely turns up as 12 bytes, then 18, and a parser written
// against whole lines will silently drop half its readings. Handling that here,
// once, keeps the field parser simple.
//
// Unlike Ph4in1's field parsing, nothing in this file depends on the 4-in-1
// board's undocumented message format — framing is framing. So it is fully
// implemented and fully tested now, before Phase B.
//
// See docs/modules/Ph4in1.md.

#ifndef AGROSENSOR_LINE_ASSEMBLER_H
#define AGROSENSOR_LINE_ASSEMBLER_H

#include <stddef.h>
#include <stdint.h>

namespace ph4in1 {

/// Longest line retained. Anything longer is dropped as noise rather than
/// truncated, because half a line parses into plausible nonsense.
constexpr size_t kMaxLineLen = 96;

class LineAssembler {
  public:
    LineAssembler() { reset(); }

    /// Feeds one received byte.
    ///
    /// Returns true when a complete, non-empty line is available via line().
    /// The line stays valid until the next feed() call.
    ///
    /// CR and LF both terminate, and a CRLF pair yields one line rather than
    /// one line plus an empty one — so the same code handles boards that end
    /// with \r, \n, or both.
    bool feed(uint8_t b);

    /// The most recently completed line, NUL-terminated. Never null.
    const char* line() const { return line_; }

    /// Length of line(), excluding the terminator.
    size_t length() const { return lineLen_; }

    /// Clears all state and statistics.
    void reset();

    /// Lines dropped for exceeding kMaxLineLen. A steadily rising count means
    /// the stream is probably binary, or the baud rate is wrong.
    uint32_t overflowCount() const { return overflowCount_; }

    /// Non-printable bytes discarded. Occasional ones are normal at power-on;
    /// a continuous stream of them is the signature of a baud mismatch.
    uint32_t discardedBytes() const { return discardedBytes_; }

    /// Lines successfully completed.
    uint32_t lineCount() const { return lineCount_; }

  private:
    char buf_[kMaxLineLen + 1];
    char line_[kMaxLineLen + 1];
    size_t bufLen_;
    size_t lineLen_;
    bool overflowed_;
    uint32_t overflowCount_;
    uint32_t discardedBytes_;
    uint32_t lineCount_;
};

} // namespace ph4in1

#endif // AGROSENSOR_LINE_ASSEMBLER_H
