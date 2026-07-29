// SPDX-License-Identifier: MIT
//
// Ph4in1 — field parser for the 4-in-1 water board (pH, light, temperature,
// water level) that streams TTL serial at 9600 baud, 8N1.
//
// *** THE WIRE FORMAT IS NOT DOCUMENTED BY THE VENDOR. ***
//
// The board has an onboard MCU that reads all four raw sensors, converts them,
// and emits the results as serial text — so we consume pre-processed values
// rather than electrode millivolts. What that text actually looks like is
// unknown until Phase B (see docs/hardware/ph-4in1-protocol.md), so this module
// is built in two halves with very different confidence levels:
//
//   LineAssembler  — framing. Format-independent, fully implemented, fully
//                    tested. Correct regardless of what Phase B finds.
//
//   parse() below   — field extraction. Handles the two shapes these boards
//                    almost always use: labelled ("pH:7.02 T:24.8") and bare
//                    positional CSV ("7.02,24.8,780,63"). The labelled path is
//                    order-independent and should survive Phase B untouched.
//                    The CSV path CANNOT know which column is which, so its
//                    column order is a caller-supplied CsvLayout whose defaults
//                    are a GUESS. Confirm them in Phase B before trusting any
//                    CSV reading.
//
// Phase B procedure: flash env:sniffer, dump the raw stream, perturb each
// channel physically (cover the LDR, dip the probe, bridge the level traces),
// note which field moves, then set CsvLayout accordingly or delete it if the
// board turns out to emit labels.
//
// See docs/modules/Ph4in1.md.

#ifndef AGROSENSOR_PH4IN1_H
#define AGROSENSOR_PH4IN1_H

#include <stddef.h>
#include <stdint.h>

namespace ph4in1 {

/// Fixed bus parameters. Note 9600 — the soil probe runs at 4800.
constexpr uint32_t kBaud = 9600;

/// Widest plausible pH. Values outside this are almost certainly a parse error
/// rather than a real measurement.
constexpr float kPhMin = 0.0f;
constexpr float kPhMax = 14.0f;

/// Maximum comma-separated values read from one line.
constexpr size_t kMaxCsvFields = 8;

enum class ParseError : uint8_t {
    None = 0,
    EmptyLine,     ///< nothing to parse
    NoFieldsFound, ///< no recognisable key or number in the line
    MalformedNumber,
    FieldCountMismatch, ///< CSV column count disagreed with CsvLayout
};

const char* parseErrorName(ParseError e);

/// Which shape a line is in.
enum class Format : uint8_t {
    Unknown = 0,
    Labelled, ///< contains alphabetic keys, e.g. "pH:7.02 T:24.8"
    Csv,      ///< numbers and separators only, e.g. "7.02,24.8,780,63"
};

/// Detects the shape of a line: any alphabetic character means Labelled.
Format detectFormat(const char* line, size_t len);

/// Column positions for the CSV path, zero-based. -1 means "not present".
///
/// *** THESE DEFAULTS ARE A GUESS, NOT A SPECIFICATION. *** They follow the
/// order the channels are listed in the vendor's own product description, which
/// is suggestive but not authoritative. Confirm each one in Phase B by moving
/// one channel at a time.
struct CsvLayout {
    int8_t phIndex = 0;
    int8_t temperatureIndex = 1;
    int8_t lightIndex = 2;
    int8_t waterLevelIndex = 3;
    /// Expected column count; 0 disables the check (useful while exploring).
    int8_t expectedCount = 0;
};

struct Reading {
    float ph = 0.0f;
    float temperatureC = 0.0f;
    float light = 0.0f;      ///< relative/raw LDR value, NOT calibrated lux
    float waterLevel = 0.0f; ///< raw/relative, non-linear — see docs

    // Per-field presence. A board that omits a channel, or a line we only
    // partially understood, must not be reported as a zero reading.
    bool hasPh = false;
    bool hasTemperature = false;
    bool hasLight = false;
    bool hasWaterLevel = false;

    /// False when pH parsed but fell outside 0–14, which points at a parse
    /// problem rather than an unusual solution.
    bool phPlausible = false;

    /// True when at least one field was extracted.
    bool valid = false;

    Format format = Format::Unknown;
    ParseError error = ParseError::EmptyLine;

    /// Number of fields extracted, for logging during Phase B.
    uint8_t fieldCount = 0;
};

/// Parses one assembled line.
///
/// Pure function over a character buffer — no serial port, no globals — so
/// every captured line from Phase B can be replayed as a host-side test.
///
/// PRECONDITION: `line` must be NUL-terminated at or before `len`. Number
/// parsing uses strtod, which stops at the NUL rather than at `len`.
/// LineAssembler::line() always satisfies this, as do string literals.
Reading parse(const char* line, size_t len, const CsvLayout& layout = CsvLayout{});

} // namespace ph4in1

#endif // AGROSENSOR_PH4IN1_H
