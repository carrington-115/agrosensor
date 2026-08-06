// SPDX-License-Identifier: MIT
//
// Ph4in1 — field parser for the 4-in-1 water board (pH, light, temperature,
// water level) that streams TTL serial at 9600 baud, 8N1.
//
// The vendor does not document the wire format. It was established on hardware
// and is recorded in docs/hardware/ph-4in1-protocol.md:
//
//     PH:37.61, W: 0, L: 108, T:  28,
//
// LABELLED ASCII, newline-terminated, free-running at ~3 Hz. The labelled path
// below handles it and is order-independent, so the CSV path — whose column
// order could only ever be a guess — is not used by this board. It stays for a
// revision that might emit bare CSV.
//
// *** THE `PH` FIELD IS RAW, NOT A pH. *** The board reported 37.61 sitting in
// air. calib::apply() maps it onto the real 0-14 scale; the range check belongs
// AFTER that, in main.cpp. Checking the raw value here against 0-14 is a bug
// this module shipped with, and it meant phWater was never published at all.
//
// The board has an onboard MCU that reads all four raw sensors and emits
// converted results, so we consume pre-processed values rather than electrode
// millivolts.
//
// See docs/modules/Ph4in1.md.

#ifndef AGROSENSOR_PH4IN1_H
#define AGROSENSOR_PH4IN1_H

#include <stddef.h>
#include <stdint.h>

namespace ph4in1 {

/// Fixed bus parameters. The soil probe also runs at 9600 — its manual says
/// 4800, but the device does not.
constexpr uint32_t kBaud = 9600;

/// The real pH scale. Applied to the value AFTER calibration, in main.cpp —
/// not to the board's raw output, which is not on this scale at all.
constexpr float kPhMin = 0.0f;
constexpr float kPhMax = 14.0f;

/// Sanity bound on the board's RAW pH field.
///
/// Deliberately wide. Hardware capture shows this board emitting `PH:37.61`
/// sitting in air — a raw figure that calibration maps onto the real scale, not
/// a pH of 37. An earlier version of this file checked the raw value against
/// 0–14, which rejected every reading the board actually produces and meant
/// `phWater` was never published at all. This bound exists only to catch
/// garbage from a corrupt line, so it must stay far wider than any plausible
/// raw reading.
constexpr float kRawPhMax = 1000.0f;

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
/// NOT USED BY THE BOARD IN HAND, which emits labelled lines. Kept for a
/// revision that emits bare CSV — and if one turns up, these defaults are still
/// a GUESS. Confirm each column by perturbing one channel at a time before
/// trusting any CSV reading.
struct CsvLayout {
    int8_t phIndex = 0;
    int8_t temperatureIndex = 1;
    int8_t lightIndex = 2;
    int8_t waterLevelIndex = 3;
    /// Expected column count; 0 disables the check (useful while exploring).
    int8_t expectedCount = 0;
};

struct Reading {
    /// The board's RAW pH field, exactly as emitted — NOT a pH value.
    ///
    /// Hardware capture shows ~37.6 in air. calib::apply() maps this onto the
    /// real 0–14 scale; until a two-point calibration is loaded, this number
    /// means nothing on its own. See docs/hardware/calibration.md.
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

    /// False when the RAW pH field is not a finite, sanely-bounded number —
    /// i.e. a corrupt line, not an unusual solution.
    ///
    /// This is NOT "the pH is in range". The raw value is not on the pH scale,
    /// so that judgement cannot be made here; it belongs after calibration, and
    /// main.cpp makes it there against kPhMin/kPhMax.
    bool phRawSane = false;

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
