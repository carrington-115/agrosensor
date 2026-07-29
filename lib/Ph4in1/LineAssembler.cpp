// SPDX-License-Identifier: MIT

#include "LineAssembler.h"

namespace ph4in1 {

namespace {
bool isPrintable(uint8_t b) { return b >= 0x20 && b <= 0x7E; }
bool isTerminator(uint8_t b) { return b == '\r' || b == '\n'; }
} // namespace

void LineAssembler::reset() {
    bufLen_ = 0;
    lineLen_ = 0;
    buf_[0] = '\0';
    line_[0] = '\0';
    overflowed_ = false;
    overflowCount_ = 0;
    discardedBytes_ = 0;
    lineCount_ = 0;
}

bool LineAssembler::feed(uint8_t b) {
    if (isTerminator(b)) {
        // An overlong line is discarded at the terminator rather than emitted
        // truncated: a partial reading that parses is worse than no reading.
        if (overflowed_) {
            overflowed_ = false;
            bufLen_ = 0;
            return false;
        }
        if (bufLen_ == 0) {
            return false; // empty line, or the second half of a CRLF pair
        }

        for (size_t i = 0; i < bufLen_; ++i) {
            line_[i] = buf_[i];
        }
        line_[bufLen_] = '\0';
        lineLen_ = bufLen_;
        bufLen_ = 0;
        ++lineCount_;
        return true;
    }

    if (!isPrintable(b)) {
        // Framing noise, or the stream is binary rather than text. Counted so
        // the caller can notice, but not allowed into a line.
        ++discardedBytes_;
        return false;
    }

    if (bufLen_ >= kMaxLineLen) {
        if (!overflowed_) {
            overflowed_ = true;
            ++overflowCount_;
        }
        return false; // keep consuming until the terminator resynchronises us
    }

    buf_[bufLen_++] = static_cast<char>(b);
    return false;
}

} // namespace ph4in1
