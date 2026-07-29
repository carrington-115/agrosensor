// SPDX-License-Identifier: MIT
//
// Host-side tests for lib/Calibration. Run with: pio test -e native

#include <unity.h>

#include <math.h>

#include "Calibration.h"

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

    return UNITY_END();
}
