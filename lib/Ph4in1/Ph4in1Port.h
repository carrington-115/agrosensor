// SPDX-License-Identifier: MIT
//
// Ph4in1Port — the I/O half of the 4-in-1 water board driver.
//
// The board free-runs: it emits lines on its own schedule with no request from
// us. So this is a pump, not a transaction — drain whatever bytes are waiting,
// hand them to the LineAssembler, and parse any completed line. Called
// repeatedly from loop(); never blocks.
//
// If Phase B shows the board is actually request-response rather than
// free-running, add a request write here and the TX pin becomes load-bearing.
//
// Compiles to nothing when ARDUINO is undefined, keeping `pio test -e native`
// buildable.

#ifndef AGROSENSOR_PH4IN1_PORT_H
#define AGROSENSOR_PH4IN1_PORT_H

#if defined(ARDUINO)

#include <Arduino.h>

#include "LineAssembler.h"
#include "Ph4in1.h"

namespace ph4in1 {

/// Bytes consumed per pump() call. Caps the time spent in one loop() iteration
/// so the WiFi stack still gets serviced on a busy stream.
constexpr size_t kMaxBytesPerPump = 64;

class Port {
  public:
    explicit Port(Stream& stream, const CsvLayout& layout = CsvLayout{})
        : stream_(stream), layout_(layout) {}

    /// Drains up to kMaxBytesPerPump bytes and parses at most one completed
    /// line. Returns true when `last()` holds a fresh reading.
    ///
    /// Deliberately stops at the first completed line rather than draining the
    /// whole buffer: the caller gets every line in order across successive
    /// calls, and no single call can monopolise loop().
    bool pump();

    /// The most recent parsed reading. Check `.valid`.
    const Reading& last() const { return last_; }

    /// The most recent raw line, for logging during bring-up.
    const char* lastLine() const { return assembler_.line(); }

    /// Framing statistics — useful for spotting a baud mismatch, which shows up
    /// as a steadily climbing discarded-byte count with no completed lines.
    const LineAssembler& framing() const { return assembler_; }

    void setLayout(const CsvLayout& layout) { layout_ = layout; }

  private:
    Stream& stream_;
    CsvLayout layout_;
    LineAssembler assembler_;
    Reading last_;
};

} // namespace ph4in1

#endif // ARDUINO
#endif // AGROSENSOR_PH4IN1_PORT_H
