// SPDX-License-Identifier: MIT
//
// Host-side tests for lib/Calibration. Run with: pio test -e native

#include <unity.h>

#include <math.h>

#include "Calibration.h"
#include "CalibrationRecord.h"

void setUp(void) {}
void tearDown(void) {}

// ---------------------------------------------------------------------------
// Two-point fit
// ---------------------------------------------------------------------------

void test_identity_passes_raw_through(void) {
    const calib::Linear c = calib::identity();
    TEST_ASSERT_TRUE(c.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 6.42f, calib::apply(c, 6.42f));
}

void test_fit_two_point_known_slope_and_offset(void) {
    // Sensor read 1.0 in pH 4.01 buffer and 2.0 in pH 7.00 buffer.
    const calib::Point a{1.0f, 4.01f};
    const calib::Point b{2.0f, 7.00f};

    const calib::Linear c = calib::fitTwoPoint(a, b);

    TEST_ASSERT_TRUE(c.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 2.99f, c.slope);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.02f, c.offset);
}

void test_fit_reproduces_its_own_calibration_points(void) {
    const calib::Point a{1.0f, 4.01f};
    const calib::Point b{2.0f, 7.00f};
    const calib::Linear c = calib::fitTwoPoint(a, b);

    TEST_ASSERT_FLOAT_WITHIN(0.001f, 4.01f, calib::apply(c, 1.0f));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 7.00f, calib::apply(c, 2.0f));
}

void test_fit_interpolates_between_points(void) {
    const calib::Linear c = calib::fitTwoPoint({1.0f, 4.01f}, {2.0f, 7.00f});
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 5.505f, calib::apply(c, 1.5f));
}

void test_fit_handles_reversed_point_order(void) {
    const calib::Linear fwd = calib::fitTwoPoint({1.0f, 4.01f}, {2.0f, 7.00f});
    const calib::Linear rev = calib::fitTwoPoint({2.0f, 7.00f}, {1.0f, 4.01f});

    TEST_ASSERT_TRUE(rev.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, fwd.slope, rev.slope);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, fwd.offset, rev.offset);
}

// Both buffers read the same raw value: the probe never left the first
// solution, or it is dead. Must refuse rather than divide by ~zero and produce
// an enormous slope.
void test_fit_rejects_identical_raw_readings(void) {
    const calib::Linear c = calib::fitTwoPoint({2.5f, 4.01f}, {2.5f, 7.00f});
    TEST_ASSERT_FALSE(c.valid);
}

void test_fit_rejects_non_finite_input(void) {
    TEST_ASSERT_FALSE(calib::fitTwoPoint({NAN, 4.01f}, {2.0f, 7.00f}).valid);
    TEST_ASSERT_FALSE(calib::fitTwoPoint({1.0f, 4.01f}, {INFINITY, 7.00f}).valid);
}

// An invalid fit must degrade to uncalibrated output, not to garbage.
void test_apply_with_invalid_fit_returns_raw(void) {
    const calib::Linear bad = calib::fitTwoPoint({2.5f, 4.01f}, {2.5f, 7.00f});
    TEST_ASSERT_FALSE(bad.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 2.5f, calib::apply(bad, 2.5f));
}

// ---------------------------------------------------------------------------
// Nernst slope
// ---------------------------------------------------------------------------

void test_slope_at_25c_is_about_59_mv(void) {
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 59.16f, calib::slopeMvAt(25.0f));
}

void test_slope_rises_with_temperature(void) {
    TEST_ASSERT_TRUE(calib::slopeMvAt(40.0f) > calib::slopeMvAt(25.0f));
    TEST_ASSERT_TRUE(calib::slopeMvAt(5.0f) < calib::slopeMvAt(25.0f));
}

void test_slope_guards_impossible_temperature(void) {
    // Below absolute zero — a garbage sensor value must not yield a negative
    // slope that would invert every subsequent reading.
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 59.16f, calib::slopeMvAt(-500.0f));
    TEST_ASSERT_FLOAT_WITHIN(0.05f, 59.16f, calib::slopeMvAt(NAN));
}

// ---------------------------------------------------------------------------
// Temperature compensation
// ---------------------------------------------------------------------------

void test_compensation_is_identity_at_reference_temp(void) {
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 4.00f, calib::compensate(4.00f, 25.0f));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 9.50f, calib::compensate(9.50f, 25.0f));
}

// pH 7 is the isopotential point: zero millivolts, so temperature cannot move
// it. This is a physical invariant, not an implementation detail.
void test_neutral_ph_unchanged_at_any_temperature(void) {
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 7.0f, calib::compensate(7.0f, 5.0f));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 7.0f, calib::compensate(7.0f, 25.0f));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 7.0f, calib::compensate(7.0f, 40.0f));
}

// Warm solution generates more mV per pH unit, so a meter assuming 25 °C
// over-states the deviation from 7. Correcting pulls the value toward 7.
void test_warm_solution_pulls_reading_toward_neutral(void) {
    const float corrected = calib::compensate(4.0f, 40.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, 4.144f, corrected);
    TEST_ASSERT_TRUE(corrected > 4.0f);
}

// Cold solution: the opposite direction.
void test_cold_solution_pushes_reading_from_neutral(void) {
    const float corrected = calib::compensate(4.0f, 5.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.005f, 3.784f, corrected);
    TEST_ASSERT_TRUE(corrected < 4.0f);
}

// The correction must be symmetric about pH 7, not biased to the acid side.
void test_compensation_symmetric_on_alkaline_side(void) {
    const float acid = calib::compensate(4.0f, 40.0f);   // 3 units below 7
    const float alkali = calib::compensate(10.0f, 40.0f); // 3 units above 7
    TEST_ASSERT_FLOAT_WITHIN(0.005f, 9.856f, alkali);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, (7.0f - acid), (alkali - 7.0f));
}

void test_compensation_honours_custom_assumed_temp(void) {
    // Assumed == actual is always identity, whatever that temperature is.
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 4.0f, calib::compensate(4.0f, 15.0f, 15.0f));
}

void test_compensation_guards_bad_input(void) {
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 4.0f, calib::compensate(4.0f, -500.0f));
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 4.0f, calib::compensate(4.0f, NAN));
    TEST_ASSERT_TRUE(isnan(calib::compensate(NAN, 25.0f)));
}

// ---------------------------------------------------------------------------
// The 4-in-1's raw pH, end to end
// ---------------------------------------------------------------------------
//
// The board emits a raw figure, not a pH — hardware capture shows ~37.6 in air.
// These assert the pipeline main.cpp now runs: calibrate the raw value FIRST,
// then judge whether the result is on the 0-14 scale. Doing it the other way
// round rejected every real reading and phWater was never published.

void test_raw_board_value_calibrates_into_the_ph_scale(void) {
    // Two buffers, as the board reads them: raw 37.61 in pH 7.00, raw 21.4 in
    // pH 4.01. Numbers chosen so the fit is checkable by hand.
    const calib::Point buffer7{37.61f, 7.00f};
    const calib::Point buffer4{21.40f, 4.01f};
    const calib::Linear fit = calib::fitTwoPoint(buffer7, buffer4);

    TEST_ASSERT_TRUE(fit.valid);

    // The raw reading that used to be discarded now lands on its buffer value.
    const float ph = calib::apply(fit, 37.61f);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 7.00f, ph);
    TEST_ASSERT_TRUE(ph >= 0.0f && ph <= 14.0f);   // publishable
}

void test_uncalibrated_raw_value_stays_out_of_range(void) {
    // With an identity fit the raw number passes through unchanged, so the
    // range check in main.cpp still omits phWater. That is correct: 37.61 is
    // not a pH. The point is that the SAME code path starts publishing the
    // moment a real calibration is loaded.
    const float ph = calib::apply(calib::identity(), 37.61f);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 37.61f, ph);
    TEST_ASSERT_FALSE(ph >= 0.0f && ph <= 14.0f);
}

// ---------------------------------------------------------------------------
// Soil nutrients — EC -> mg/kg least squares
// ---------------------------------------------------------------------------

void test_identity_nutrient_passes_ec_through(void) {
    const calib::NutrientFit f = calib::identityNutrient();
    TEST_ASSERT_FALSE(f.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 380.0f, calib::applyNutrient(f, 380.0f));
}

void test_fit_nutrient_recovers_a_known_line(void) {
    // lab = 0.25 * ec + 10
    const calib::NutrientPoint pts[4] = {
        {100.0f, 35.0f}, {200.0f, 60.0f}, {400.0f, 110.0f}, {800.0f, 210.0f}};
    const calib::NutrientFit f = calib::fitNutrient(pts, 4);

    TEST_ASSERT_TRUE(f.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.25f, f.coefficient);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 10.0f, f.offset);
}

void test_fit_nutrient_from_two_points(void) {
    // The realistic floor: two lab assays is what most people will manage.
    const calib::NutrientPoint pts[2] = {{200.0f, 60.0f}, {600.0f, 160.0f}};
    const calib::NutrientFit f = calib::fitNutrient(pts, 2);

    TEST_ASSERT_TRUE(f.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.25f, f.coefficient);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 10.0f, f.offset);
}

void test_fit_nutrient_averages_scattered_points(void) {
    // Real lab pairs do not sit on a line. The fit must pass between them
    // rather than through any one of them.
    const calib::NutrientPoint pts[4] = {
        {100.0f, 30.0f}, {200.0f, 65.0f}, {300.0f, 85.0f}, {400.0f, 120.0f}};
    const calib::NutrientFit f = calib::fitNutrient(pts, 4);

    TEST_ASSERT_TRUE(f.valid);
    TEST_ASSERT_TRUE(f.coefficient > 0.25f && f.coefficient < 0.35f);
}

void test_fit_nutrient_refuses_a_single_point(void) {
    const calib::NutrientPoint pts[1] = {{200.0f, 60.0f}};
    TEST_ASSERT_FALSE(calib::fitNutrient(pts, 1).valid);
    TEST_ASSERT_FALSE(calib::fitNutrient(pts, 0).valid);
}

void test_fit_nutrient_refuses_samples_with_no_ec_range(void) {
    // Every sample taken at the same conductivity. There is nothing to fit
    // across, and the slope would be noise over noise — a confident
    // coefficient derived from no variation is worse than none, because it
    // flips npkEstimated to false and tells the dashboard to trust it.
    const calib::NutrientPoint pts[3] = {{380.0f, 95.0f}, {380.0f, 97.0f}, {380.0f, 93.0f}};
    TEST_ASSERT_FALSE(calib::fitNutrient(pts, 3).valid);
}

void test_fit_nutrient_refuses_null(void) {
    TEST_ASSERT_FALSE(calib::fitNutrient(nullptr, 4).valid);
}

void test_fit_nutrient_rejects_the_whole_set_on_one_bad_row(void) {
    // A lab result nobody can explain should stop the fit, not skew it quietly.
    calib::NutrientPoint pts[3] = {{100.0f, 35.0f}, {200.0f, 60.0f}, {400.0f, 110.0f}};
    pts[1].lab = 1.0f / 0.0f; // inf
    TEST_ASSERT_FALSE(calib::fitNutrient(pts, 3).valid);
}

void test_apply_nutrient_uses_the_fit(void) {
    const calib::NutrientPoint pts[2] = {{200.0f, 60.0f}, {600.0f, 160.0f}};
    const calib::NutrientFit f = calib::fitNutrient(pts, 2);
    TEST_ASSERT_FLOAT_WITHIN(0.5f, 110.0f, calib::applyNutrient(f, 400.0f));
}

// ---------------------------------------------------------------------------
// Persistence record
// ---------------------------------------------------------------------------

namespace {

calib::Record sampleRecord() {
    calib::Record r;
    r.ph.slope = 1.02f;
    r.ph.offset = -0.15f;
    r.ph.valid = true;
    r.nitrogen.coefficient = 0.25f;
    r.nitrogen.offset = 10.0f;
    r.nitrogen.valid = true;
    r.phosphorus.coefficient = 0.13f;
    r.phosphorus.offset = 4.0f;
    r.phosphorus.valid = true;
    r.potassium.coefficient = 0.55f;
    r.potassium.offset = -2.5f;
    r.potassium.valid = true;
    return r;
}

} // namespace

void test_record_round_trips(void) {
    const calib::Record in = sampleRecord();
    uint8_t buf[calib::kRecordBytes] = {0};

    TEST_ASSERT_EQUAL_size_t(calib::kRecordBytes, calib::serialize(buf, sizeof(buf), in));

    calib::Record out;
    TEST_ASSERT_TRUE(calib::deserialize(buf, sizeof(buf), out));

    TEST_ASSERT_FLOAT_WITHIN(0.0001f, in.ph.slope, out.ph.slope);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, in.ph.offset, out.ph.offset);
    TEST_ASSERT_TRUE(out.ph.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, in.nitrogen.coefficient, out.nitrogen.coefficient);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, in.phosphorus.offset, out.phosphorus.offset);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, in.potassium.coefficient, out.potassium.coefficient);
    TEST_ASSERT_TRUE(out.potassium.valid);
}

void test_record_preserves_invalid_flags(void) {
    // A node calibrated for pH but not for NPK must come back that way, not
    // with three fits it never had.
    calib::Record in = sampleRecord();
    in.nitrogen.valid = false;
    uint8_t buf[calib::kRecordBytes] = {0};
    calib::serialize(buf, sizeof(buf), in);

    calib::Record out;
    TEST_ASSERT_TRUE(calib::deserialize(buf, sizeof(buf), out));
    TEST_ASSERT_FALSE(out.nitrogen.valid);
    TEST_ASSERT_TRUE(out.phosphorus.valid);
}

void test_record_rejects_a_corrupt_byte(void) {
    // A single decayed flash cell must produce "no calibration", never a
    // silently rescaled one.
    const calib::Record in = sampleRecord();
    uint8_t buf[calib::kRecordBytes] = {0};
    calib::serialize(buf, sizeof(buf), in);
    buf[7] ^= 0x01;

    calib::Record out;
    TEST_ASSERT_FALSE(calib::deserialize(buf, sizeof(buf), out));
}

void test_record_rejects_wrong_magic(void) {
    uint8_t buf[calib::kRecordBytes] = {0};
    calib::serialize(buf, sizeof(buf), sampleRecord());
    buf[0] = 'X';

    calib::Record out;
    TEST_ASSERT_FALSE(calib::deserialize(buf, sizeof(buf), out));
}

void test_record_rejects_a_different_version(void) {
    // Fields move between versions. Reading them anyway would apply one
    // nutrient's coefficient to another, which nothing downstream can detect.
    uint8_t buf[calib::kRecordBytes] = {0};
    calib::serialize(buf, sizeof(buf), sampleRecord());
    buf[2] = calib::kRecordVersion + 1;

    calib::Record out;
    TEST_ASSERT_FALSE(calib::deserialize(buf, sizeof(buf), out));
}

void test_record_rejects_short_buffer(void) {
    uint8_t buf[calib::kRecordBytes] = {0};
    calib::serialize(buf, sizeof(buf), sampleRecord());

    calib::Record out;
    TEST_ASSERT_FALSE(calib::deserialize(buf, calib::kRecordBytes - 1, out));
    TEST_ASSERT_FALSE(calib::deserialize(nullptr, calib::kRecordBytes, out));
}

void test_serialize_refuses_small_buffer(void) {
    uint8_t small[4] = {0};
    TEST_ASSERT_EQUAL_size_t(0, calib::serialize(small, sizeof(small), sampleRecord()));
    TEST_ASSERT_EQUAL_size_t(0, calib::serialize(nullptr, calib::kRecordBytes, sampleRecord()));
}

void test_failed_deserialize_leaves_target_untouched(void) {
    // The caller keeps whatever calibration it already had.
    calib::Record existing = sampleRecord();
    uint8_t junk[calib::kRecordBytes] = {0};

    TEST_ASSERT_FALSE(calib::deserialize(junk, sizeof(junk), existing));
    TEST_ASSERT_TRUE(existing.ph.valid);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 1.02f, existing.ph.slope);
}

void test_checksum_detects_reordering(void) {
    // Why Fletcher-16 and not an additive sum: a plain sum cannot tell these
    // apart, and a half-erased sector reorders as easily as it zeroes.
    const uint8_t a[4] = {1, 2, 3, 4};
    const uint8_t b[4] = {4, 3, 2, 1};
    TEST_ASSERT_NOT_EQUAL(calib::checksum(a, 4), calib::checksum(b, 4));
}

int main(int, char**) {
    UNITY_BEGIN();

    RUN_TEST(test_identity_passes_raw_through);
    RUN_TEST(test_fit_two_point_known_slope_and_offset);
    RUN_TEST(test_fit_reproduces_its_own_calibration_points);
    RUN_TEST(test_fit_interpolates_between_points);
    RUN_TEST(test_fit_handles_reversed_point_order);
    RUN_TEST(test_fit_rejects_identical_raw_readings);
    RUN_TEST(test_fit_rejects_non_finite_input);
    RUN_TEST(test_apply_with_invalid_fit_returns_raw);

    RUN_TEST(test_slope_at_25c_is_about_59_mv);
    RUN_TEST(test_slope_rises_with_temperature);
    RUN_TEST(test_slope_guards_impossible_temperature);

    RUN_TEST(test_compensation_is_identity_at_reference_temp);
    RUN_TEST(test_neutral_ph_unchanged_at_any_temperature);
    RUN_TEST(test_warm_solution_pulls_reading_toward_neutral);
    RUN_TEST(test_cold_solution_pushes_reading_from_neutral);
    RUN_TEST(test_compensation_symmetric_on_alkaline_side);
    RUN_TEST(test_compensation_honours_custom_assumed_temp);
    RUN_TEST(test_compensation_guards_bad_input);

    RUN_TEST(test_raw_board_value_calibrates_into_the_ph_scale);
    RUN_TEST(test_uncalibrated_raw_value_stays_out_of_range);

    RUN_TEST(test_identity_nutrient_passes_ec_through);
    RUN_TEST(test_fit_nutrient_recovers_a_known_line);
    RUN_TEST(test_fit_nutrient_from_two_points);
    RUN_TEST(test_fit_nutrient_averages_scattered_points);
    RUN_TEST(test_fit_nutrient_refuses_a_single_point);
    RUN_TEST(test_fit_nutrient_refuses_samples_with_no_ec_range);
    RUN_TEST(test_fit_nutrient_refuses_null);
    RUN_TEST(test_fit_nutrient_rejects_the_whole_set_on_one_bad_row);
    RUN_TEST(test_apply_nutrient_uses_the_fit);

    RUN_TEST(test_record_round_trips);
    RUN_TEST(test_record_preserves_invalid_flags);
    RUN_TEST(test_record_rejects_a_corrupt_byte);
    RUN_TEST(test_record_rejects_wrong_magic);
    RUN_TEST(test_record_rejects_a_different_version);
    RUN_TEST(test_record_rejects_short_buffer);
    RUN_TEST(test_serialize_refuses_small_buffer);
    RUN_TEST(test_failed_deserialize_leaves_target_untouched);
    RUN_TEST(test_checksum_detects_reordering);

    return UNITY_END();
}
