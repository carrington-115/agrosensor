// SPDX-License-Identifier: MIT
//
// Host-side tests for lib/Ph4in1. Run with: pio test -e native
//
// Two very different confidence levels here, and the split is deliberate:
//
//   LineAssembler tests assert real requirements. Framing does not depend on
//   the 4-in-1's undocumented message format, so these are permanent.
//
//   parse() tests assert that the parser behaves correctly GIVEN a format.
//   They do not claim the board actually emits these formats — that is Phase B's
//   job. Once real frames are captured, add them as fixtures here.

#include <unity.h>

#include <string.h>

#include "LineAssembler.h"
#include "Ph4in1.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

/// Feeds a whole string, returning how many complete lines came out.
size_t feedAll(ph4in1::LineAssembler& la, const char* s) {
    size_t lines = 0;
    for (const char* p = s; *p != '\0'; ++p) {
        if (la.feed(static_cast<uint8_t>(*p))) {
            ++lines;
        }
    }
    return lines;
}

ph4in1::Reading parseStr(const char* s) {
    return ph4in1::parse(s, strlen(s));
}

} // namespace

// ---------------------------------------------------------------------------
// LineAssembler — framing
// ---------------------------------------------------------------------------

void test_assembles_simple_line(void) {
    ph4in1::LineAssembler la;
    TEST_ASSERT_EQUAL_size_t(1, feedAll(la, "pH:7.02\n"));
    TEST_ASSERT_EQUAL_STRING("pH:7.02", la.line());
    TEST_ASSERT_EQUAL_size_t(7, la.length());
}

// The reason this class exists: serial data arrives in arbitrary chunks, and a
// parser fed whole-lines-only would silently drop half its readings.
void test_line_split_across_reads_is_reassembled(void) {
    ph4in1::LineAssembler la;
    TEST_ASSERT_EQUAL_size_t(0, feedAll(la, "pH:7.0"));
    TEST_ASSERT_EQUAL_size_t(1, feedAll(la, "2 T:24.8\n"));
    TEST_ASSERT_EQUAL_STRING("pH:7.02 T:24.8", la.line());
}

void test_crlf_yields_one_line_not_two(void) {
    ph4in1::LineAssembler la;
    TEST_ASSERT_EQUAL_size_t(1, feedAll(la, "a=1\r\n"));
    TEST_ASSERT_EQUAL_UINT32(1, la.lineCount());
}

void test_bare_cr_terminates(void) {
    ph4in1::LineAssembler la;
    TEST_ASSERT_EQUAL_size_t(1, feedAll(la, "a=1\r"));
    TEST_ASSERT_EQUAL_STRING("a=1", la.line());
}

void test_multiple_lines_emitted_in_order(void) {
    ph4in1::LineAssembler la;
    size_t emitted = 0;
    const char* s = "one\ntwo\n";
    const char* expect[] = {"one", "two"};
    for (const char* p = s; *p != '\0'; ++p) {
        if (la.feed(static_cast<uint8_t>(*p))) {
            TEST_ASSERT_EQUAL_STRING(expect[emitted], la.line());
            ++emitted;
        }
    }
    TEST_ASSERT_EQUAL_size_t(2, emitted);
}

void test_blank_lines_are_ignored(void) {
    ph4in1::LineAssembler la;
    TEST_ASSERT_EQUAL_size_t(1, feedAll(la, "\n\n\r\nx=1\n"));
    TEST_ASSERT_EQUAL_STRING("x=1", la.line());
}

// Leading garbage at power-on must not be absorbed into the first real reading.
void test_non_printable_bytes_are_discarded(void) {
    ph4in1::LineAssembler la;
    la.feed(0x00);
    la.feed(0xFF);
    la.feed(0x1B);
    TEST_ASSERT_EQUAL_UINT32(3, la.discardedBytes());
    TEST_ASSERT_EQUAL_size_t(1, feedAll(la, "pH:7.0\n"));
    TEST_ASSERT_EQUAL_STRING("pH:7.0", la.line());
}

// An overlong line is dropped whole, never truncated: a half-line that parses
// produces a plausible wrong reading, which is worse than no reading.
void test_overlong_line_is_dropped_not_truncated(void) {
    ph4in1::LineAssembler la;
    for (size_t i = 0; i < ph4in1::kMaxLineLen + 20; ++i) {
        TEST_ASSERT_FALSE(la.feed('x'));
    }
    TEST_ASSERT_FALSE(la.feed('\n'));
    TEST_ASSERT_EQUAL_UINT32(1, la.overflowCount());
    TEST_ASSERT_EQUAL_UINT32(0, la.lineCount());
}

// After an overflow the terminator must resynchronise us, or one bad line would
// poison the stream forever.
void test_recovers_after_overflow(void) {
    ph4in1::LineAssembler la;
    for (size_t i = 0; i < ph4in1::kMaxLineLen + 5; ++i) {
        la.feed('x');
    }
    la.feed('\n');
    TEST_ASSERT_EQUAL_size_t(1, feedAll(la, "pH:7.0\n"));
    TEST_ASSERT_EQUAL_STRING("pH:7.0", la.line());
}

void test_reset_clears_state_and_counters(void) {
    ph4in1::LineAssembler la;
    feedAll(la, "abc\n");
    la.feed(0x00);
    la.reset();
    TEST_ASSERT_EQUAL_UINT32(0, la.lineCount());
    TEST_ASSERT_EQUAL_UINT32(0, la.discardedBytes());
    TEST_ASSERT_EQUAL_size_t(0, la.length());
}

// ---------------------------------------------------------------------------
// Format detection
// ---------------------------------------------------------------------------

void test_detects_labelled_format(void) {
    const char* s = "pH:7.02 T:24.8";
    TEST_ASSERT_EQUAL(ph4in1::Format::Labelled, ph4in1::detectFormat(s, strlen(s)));
}

void test_detects_csv_format(void) {
    const char* s = "7.02,24.8,780,63";
    TEST_ASSERT_EQUAL(ph4in1::Format::Csv, ph4in1::detectFormat(s, strlen(s)));
}

void test_detect_handles_empty_and_null(void) {
    TEST_ASSERT_EQUAL(ph4in1::Format::Unknown, ph4in1::detectFormat("", 0));
    TEST_ASSERT_EQUAL(ph4in1::Format::Unknown, ph4in1::detectFormat(nullptr, 5));
}

// ---------------------------------------------------------------------------
// Labelled parsing
// ---------------------------------------------------------------------------

void test_parses_all_four_labelled_fields(void) {
    const ph4in1::Reading r = parseStr("pH:7.02 T:24.8 L:780 W:63");

    TEST_ASSERT_TRUE(r.valid);
    TEST_ASSERT_EQUAL(ph4in1::ParseError::None, r.error);
    TEST_ASSERT_EQUAL_UINT8(4, r.fieldCount);
    TEST_ASSERT_TRUE(r.hasPh && r.hasTemperature && r.hasLight && r.hasWaterLevel);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 7.02f, r.ph);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 24.8f, r.temperatureC);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 780.0f, r.light);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 63.0f, r.waterLevel);
}

// Labels make order irrelevant, which is why the labelled path should survive
// Phase B regardless of what order the board actually uses.
void test_labelled_parsing_is_order_independent(void) {
    const ph4in1::Reading r = parseStr("W:63 L:780 T:24.8 pH:7.02");
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 7.02f, r.ph);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 63.0f, r.waterLevel);
}

void test_accepts_equals_and_space_separators(void) {
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 6.5f, parseStr("pH=6.5").ph);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 6.5f, parseStr("pH 6.5").ph);
}

void test_accepts_long_label_names(void) {
    const ph4in1::Reading r = parseStr("Temperature:21.5 Light:400 Level:12");
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 21.5f, r.temperatureC);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 400.0f, r.light);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 12.0f, r.waterLevel);
}

// "level" must beat the single-character "l" light alias, or water level would
// be silently written into the light field.
void test_level_label_is_not_swallowed_by_light_alias(void) {
    const ph4in1::Reading r = parseStr("Level:42");
    TEST_ASSERT_TRUE(r.hasWaterLevel);
    TEST_ASSERT_FALSE(r.hasLight);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 42.0f, r.waterLevel);
}

// A board that reports only some channels must not yield zeros for the rest.
void test_partial_line_reports_only_present_fields(void) {
    const ph4in1::Reading r = parseStr("pH:7.02");
    TEST_ASSERT_TRUE(r.valid);
    TEST_ASSERT_TRUE(r.hasPh);
    TEST_ASSERT_FALSE(r.hasTemperature);
    TEST_ASSERT_FALSE(r.hasLight);
    TEST_ASSERT_FALSE(r.hasWaterLevel);
    TEST_ASSERT_EQUAL_UINT8(1, r.fieldCount);
}

void test_unrecognised_labels_are_skipped_not_fatal(void) {
    const ph4in1::Reading r = parseStr("xyz:99 pH:7.02");
    TEST_ASSERT_TRUE(r.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 7.02f, r.ph);
}

void test_negative_temperature_parses(void) {
    const ph4in1::Reading r = parseStr("T:-3.5");
    TEST_ASSERT_TRUE(r.hasTemperature);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, -3.5f, r.temperatureC);
}

// Outside 0–14 points at a parse problem, not an exotic solution.
void test_implausible_ph_is_flagged(void) {
    const ph4in1::Reading r = parseStr("pH:99.0");
    TEST_ASSERT_TRUE(r.hasPh);
    TEST_ASSERT_FALSE(r.phPlausible);
}

void test_plausible_ph_is_accepted(void) {
    TEST_ASSERT_TRUE(parseStr("pH:7.02").phPlausible);
    TEST_ASSERT_TRUE(parseStr("pH:0.0").phPlausible);
    TEST_ASSERT_TRUE(parseStr("pH:14.0").phPlausible);
}

void test_label_with_no_number_is_not_a_reading(void) {
    const ph4in1::Reading r = parseStr("pH:");
    TEST_ASSERT_FALSE(r.valid);
    TEST_ASSERT_EQUAL(ph4in1::ParseError::NoFieldsFound, r.error);
}

// ---------------------------------------------------------------------------
// CSV parsing
// ---------------------------------------------------------------------------

void test_parses_csv_with_default_layout(void) {
    const ph4in1::Reading r = parseStr("7.02,24.8,780,63");

    TEST_ASSERT_TRUE(r.valid);
    TEST_ASSERT_EQUAL(ph4in1::Format::Csv, r.format);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 7.02f, r.ph);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 24.8f, r.temperatureC);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 780.0f, r.light);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 63.0f, r.waterLevel);
}

void test_csv_honours_custom_column_order(void) {
    ph4in1::CsvLayout layout;
    layout.waterLevelIndex = 0;
    layout.lightIndex = 1;
    layout.temperatureIndex = 2;
    layout.phIndex = 3;

    const char* s = "63,780,24.8,7.02";
    const ph4in1::Reading r = ph4in1::parse(s, strlen(s), layout);

    TEST_ASSERT_FLOAT_WITHIN(0.001f, 7.02f, r.ph);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 63.0f, r.waterLevel);
}

void test_csv_negative_index_means_field_absent(void) {
    ph4in1::CsvLayout layout;
    layout.waterLevelIndex = -1;

    const char* s = "7.02,24.8,780";
    const ph4in1::Reading r = ph4in1::parse(s, strlen(s), layout);

    TEST_ASSERT_TRUE(r.valid);
    TEST_ASSERT_FALSE(r.hasWaterLevel);
    TEST_ASSERT_EQUAL_UINT8(3, r.fieldCount);
}

// Refusing beats guessing: a pH read out of the light column would look
// entirely reasonable and be entirely wrong.
void test_csv_column_count_mismatch_is_refused(void) {
    ph4in1::CsvLayout layout;
    layout.expectedCount = 4;

    const char* s = "7.02,24.8"; // only two columns
    const ph4in1::Reading r = ph4in1::parse(s, strlen(s), layout);

    TEST_ASSERT_FALSE(r.valid);
    TEST_ASSERT_EQUAL(ph4in1::ParseError::FieldCountMismatch, r.error);
    TEST_ASSERT_FALSE(r.hasPh);
}

void test_csv_expected_count_zero_disables_the_check(void) {
    const ph4in1::Reading r = parseStr("7.02,24.8"); // default expectedCount == 0
    TEST_ASSERT_TRUE(r.valid);
}

void test_csv_tolerates_spaces_and_semicolons(void) {
    const ph4in1::Reading r = parseStr("7.02; 24.8; 780; 63");
    TEST_ASSERT_TRUE(r.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 24.8f, r.temperatureC);
}

// ---------------------------------------------------------------------------
// Degenerate input
// ---------------------------------------------------------------------------

void test_empty_line_is_not_a_reading(void) {
    const ph4in1::Reading r = ph4in1::parse("", 0);
    TEST_ASSERT_FALSE(r.valid);
    TEST_ASSERT_EQUAL(ph4in1::ParseError::EmptyLine, r.error);
}

void test_null_line_is_not_a_reading(void) {
    const ph4in1::Reading r = ph4in1::parse(nullptr, 10);
    TEST_ASSERT_FALSE(r.valid);
}

void test_line_with_no_numbers_is_not_a_reading(void) {
    const ph4in1::Reading r = parseStr("---");
    TEST_ASSERT_FALSE(r.valid);
    TEST_ASSERT_EQUAL(ph4in1::ParseError::NoFieldsFound, r.error);
}

void test_parse_error_name_never_null(void) {
    TEST_ASSERT_NOT_NULL(ph4in1::parseErrorName(ph4in1::ParseError::None));
    TEST_ASSERT_NOT_NULL(ph4in1::parseErrorName(static_cast<ph4in1::ParseError>(99)));
}

int main(int, char**) {
    UNITY_BEGIN();

    RUN_TEST(test_assembles_simple_line);
    RUN_TEST(test_line_split_across_reads_is_reassembled);
    RUN_TEST(test_crlf_yields_one_line_not_two);
    RUN_TEST(test_bare_cr_terminates);
    RUN_TEST(test_multiple_lines_emitted_in_order);
    RUN_TEST(test_blank_lines_are_ignored);
    RUN_TEST(test_non_printable_bytes_are_discarded);
    RUN_TEST(test_overlong_line_is_dropped_not_truncated);
    RUN_TEST(test_recovers_after_overflow);
    RUN_TEST(test_reset_clears_state_and_counters);

    RUN_TEST(test_detects_labelled_format);
    RUN_TEST(test_detects_csv_format);
    RUN_TEST(test_detect_handles_empty_and_null);

    RUN_TEST(test_parses_all_four_labelled_fields);
    RUN_TEST(test_labelled_parsing_is_order_independent);
    RUN_TEST(test_accepts_equals_and_space_separators);
    RUN_TEST(test_accepts_long_label_names);
    RUN_TEST(test_level_label_is_not_swallowed_by_light_alias);
    RUN_TEST(test_partial_line_reports_only_present_fields);
    RUN_TEST(test_unrecognised_labels_are_skipped_not_fatal);
    RUN_TEST(test_negative_temperature_parses);
    RUN_TEST(test_implausible_ph_is_flagged);
    RUN_TEST(test_plausible_ph_is_accepted);
    RUN_TEST(test_label_with_no_number_is_not_a_reading);

    RUN_TEST(test_parses_csv_with_default_layout);
    RUN_TEST(test_csv_honours_custom_column_order);
    RUN_TEST(test_csv_negative_index_means_field_absent);
    RUN_TEST(test_csv_column_count_mismatch_is_refused);
    RUN_TEST(test_csv_expected_count_zero_disables_the_check);
    RUN_TEST(test_csv_tolerates_spaces_and_semicolons);

    RUN_TEST(test_empty_line_is_not_a_reading);
    RUN_TEST(test_null_line_is_not_a_reading);
    RUN_TEST(test_line_with_no_numbers_is_not_a_reading);
    RUN_TEST(test_parse_error_name_never_null);

    return UNITY_END();
}
