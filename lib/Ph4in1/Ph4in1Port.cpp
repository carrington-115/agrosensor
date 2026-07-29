// SPDX-License-Identifier: MIT

#include "Ph4in1Port.h"

#if defined(ARDUINO)

namespace ph4in1 {

bool Port::pump() {
    for (size_t n = 0; n < kMaxBytesPerPump; ++n) {
        const int b = stream_.read();
        if (b < 0) {
            return false; // nothing more waiting
        }
        if (assembler_.feed(static_cast<uint8_t>(b))) {
            last_ = parse(assembler_.line(), assembler_.length(), layout_);
            return true;
        }
    }
    return false; // hit the per-call budget mid-line; resumes next call
}

} // namespace ph4in1

#endif // ARDUINO
