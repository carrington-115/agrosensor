// SPDX-License-Identifier: MIT

#include "Ph4in1.h"

#include <stdlib.h>
#include <string.h>

namespace ph4in1 {

namespace {

bool isAlpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool startsNumber(const char* p) {
    return isDigit(*p) || ((*p == '-' || *p == '+' || *p == '.') && isDigit(p[1]));
}
char lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c; }

enum class Field : uint8_t { None, Ph, Temperature, Light, WaterLevel };

/// Key aliases, LONGEST FIRST. Order matters: "level" must be tested before
/// "l", or a water-level label would be swallowed by the light alias.
struct KeyAlias {
    const char* key;
    Field field;
};
const KeyAlias kAliases[] = {
    {"temperature", Field::Temperature},
    {"waterlevel", Field::WaterLevel},
    {"moisture", Field::WaterLevel},
    {"level", Field::WaterLevel},
    {"light", Field::Light},
    {"water", Field::WaterLevel},
    {"temp", Field::Temperature},
    {"lux", Field::Light},
    {"ldr", Field::Light},
    {"ph", Field::Ph},
    {"wl", Field::WaterLevel},
    {"lv", Field::WaterLevel},
    {"t", Field::Temperature},
    {"l", Field::Light},
    {"w", Field::WaterLevel},
};

/// Case-insensitive longest-prefix match against the alias table.
Field matchKey(const char* token, size_t tokenLen) {
    for (const KeyAlias& a : kAliases) {
        const size_t aliasLen = strlen(a.key);
        if (aliasLen > tokenLen) {
            continue;
        }
        bool same = true;
        for (size_t i = 0; i < aliasLen; ++i) {
            if (lower(token[i]) != a.key[i]) {
                same = false;
                break;
            }
        }
        if (same) {
            return a.field;
        }
    }
    return Field::None;
}

void assign(Reading& r, Field f, float v) {
    switch (f) {
        case Field::Ph:
            r.ph = v;
            r.hasPh = true;
            // Sanity only, NOT a pH-range check: the board emits a raw figure
            // (~37.6 in air) that calibration maps onto the 0-14 scale. Testing
            // the raw value against 0-14 here rejected every real reading.
            // v != v catches NaN without pulling in <math.h>.
            r.phRawSane = (v == v) && (v > -kRawPhMax) && (v < kRawPhMax);
            break;
        case Field::Temperature:
            r.temperatureC = v;
            r.hasTemperature = true;
            break;
        case Field::Light:
            r.light = v;
            r.hasLight = true;
            break;
        case Field::WaterLevel:
            r.waterLevel = v;
            r.hasWaterLevel = true;
            break;
        case Field::None:
            return;
    }
    ++r.fieldCount;
}

Reading parseLabelled(const char* line, size_t len) {
    Reading r;
    r.format = Format::Labelled;

    size_t i = 0;
    while (i < len) {
        if (!isAlpha(line[i])) {
            ++i;
            continue;
        }

        // Collect the alphabetic key token.
        const size_t keyStart = i;
        while (i < len && isAlpha(line[i])) {
            ++i;
        }
        const Field field = matchKey(&line[keyStart], i - keyStart);
        if (field == Field::None) {
            continue; // unrecognised label — skip it, keep scanning
        }

        // Skip separators between key and value (':', '=', whitespace).
        while (i < len && (line[i] == ':' || line[i] == '=' || line[i] == ' ' || line[i] == '\t')) {
            ++i;
        }
        if (i >= len || !startsNumber(&line[i])) {
            continue; // label with no number after it
        }

        char* end = nullptr;
        const float v = static_cast<float>(strtod(&line[i], &end));
        if (end == &line[i]) {
            r.error = ParseError::MalformedNumber;
            return r;
        }
        assign(r, field, v);
        i = static_cast<size_t>(end - line);
    }

    r.valid = r.fieldCount > 0;
    r.error = r.valid ? ParseError::None : ParseError::NoFieldsFound;
    return r;
}

Reading parseCsv(const char* line, size_t len, const CsvLayout& layout) {
    Reading r;
    r.format = Format::Csv;

    float values[kMaxCsvFields];
    size_t count = 0;

    size_t i = 0;
    while (i < len && count < kMaxCsvFields) {
        if (!startsNumber(&line[i])) {
            ++i;
            continue;
        }
        char* end = nullptr;
        const float v = static_cast<float>(strtod(&line[i], &end));
        if (end == &line[i]) {
            ++i;
            continue;
        }
        values[count++] = v;
        i = static_cast<size_t>(end - line);
    }

    if (count == 0) {
        r.error = ParseError::NoFieldsFound;
        return r;
    }

    if (layout.expectedCount > 0 && count != static_cast<size_t>(layout.expectedCount)) {
        // Column count disagrees with the configured layout, so we cannot know
        // which value is which. Refusing beats guessing: a pH silently read out
        // of the light column would look entirely reasonable.
        r.error = ParseError::FieldCountMismatch;
        r.fieldCount = static_cast<uint8_t>(count);
        return r;
    }

    const struct {
        int8_t index;
        Field field;
    } mapping[] = {
        {layout.phIndex, Field::Ph},
        {layout.temperatureIndex, Field::Temperature},
        {layout.lightIndex, Field::Light},
        {layout.waterLevelIndex, Field::WaterLevel},
    };

    for (const auto& m : mapping) {
        if (m.index >= 0 && static_cast<size_t>(m.index) < count) {
            assign(r, m.field, values[m.index]);
        }
    }

    r.valid = r.fieldCount > 0;
    r.error = r.valid ? ParseError::None : ParseError::NoFieldsFound;
    return r;
}

} // namespace

const char* parseErrorName(ParseError e) {
    switch (e) {
        case ParseError::None:               return "ok";
        case ParseError::EmptyLine:          return "empty-line";
        case ParseError::NoFieldsFound:      return "no-fields-found";
        case ParseError::MalformedNumber:    return "malformed-number";
        case ParseError::FieldCountMismatch: return "field-count-mismatch";
    }
    return "unknown";
}

Format detectFormat(const char* line, size_t len) {
    if (line == nullptr || len == 0) {
        return Format::Unknown;
    }
    for (size_t i = 0; i < len; ++i) {
        if (isAlpha(line[i])) {
            return Format::Labelled;
        }
    }
    return Format::Csv;
}

Reading parse(const char* line, size_t len, const CsvLayout& layout) {
    if (line == nullptr || len == 0) {
        return Reading{}; // error defaults to EmptyLine
    }

    switch (detectFormat(line, len)) {
        case Format::Labelled:
            return parseLabelled(line, len);
        case Format::Csv:
            return parseCsv(line, len, layout);
        case Format::Unknown:
        default: {
            Reading r;
            r.error = ParseError::NoFieldsFound;
            return r;
        }
    }
}

} // namespace ph4in1
