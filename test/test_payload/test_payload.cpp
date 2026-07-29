// SPDX-License-Identifier: MIT
//
// Host-side tests for lib/Telemetry Payload. Run with: pio test -e native

#include <unity.h>

#include <string.h>

#include "Payload.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

telemetry::Snapshot fullSnapshot() {
    telemetry::Snapshot s;
    s.sensorId = "AGS-001";
    s.firmware = "0.1.0";
    s.epoch = 1753900000UL;
    s.uptimeSeconds = 38211;
    s.rssi = -62;
    s.hasRssi = true;

    s.soilTemperature = 24.8f;
    s.hasSoilTemperature = true;
    s.moisture = 42.5f;
    s.hasMoisture = true;
    s.salinity = 0.38f;
    s.hasSalinity = true;
    s.soilPh = 6.8f;
    s.hasSoilPh = true;
    s.nitrogen = 95;
    s.phosphorus = 52;
    s.potassium = 210;
    s.hasNpk = true;

    s.waterPh = 7.1f;
    s.hasWaterPh = true;
    s.waterTemperature = 23.4f;
    s.hasWaterTemperature = true;
    s.light = 780.0f;
    s.hasLight = true;
    s.waterLevel = 63.0f;
    s.hasWaterLevel = true;

    return s;
}

/// Counts brace balance — a cheap structural check that catches the classic
/// hand-rolled-JSON failure of an unclosed nested object.
int braceBalance(const char* s) {
    int depth = 0;
    int minDepth = 0;
    for (const char* p = s; *p != '\0'; ++p) {
        if (*p == '{') {
            ++depth;
        } else if (*p == '}') {
            --depth;
            if (depth < minDepth) {
                minDepth = depth;
            }
        }
    }
    return (minDepth < 0) ? -1 : depth;
}

bool hasSubstring(const char* haystack, const char* needle) {
    return strstr(haystack, needle) != nullptr;
}

} // namespace

// ---------------------------------------------------------------------------
// Full document
// ---------------------------------------------------------------------------

void test_full_snapshot_exact_json(void) {
    char buf[telemetry::kMaxJsonLen];
    const size_t n = telemetry::buildJson(buf, sizeof(buf), fullSnapshot());

    const char* expected =
        "{\"v\":1,\"sensorId\":\"AGS-001\",\"ts\":1753900000,"
        "\"readings\":{\"temperature\":24.8,\"moisture\":42.5,\"salinity\":0.380,"
        "\"phSoil\":6.80,\"npk\":{\"nitrogen\":95,\"phosphorus\":52,\"potassium\":210},"
        "\"phWater\":7.10,\"waterTemperature\":23.4,\"sunlight\":780,\"waterLevel\":63},"
        "\"quality\":{\"npkEstimated\":true,\"stabilising\":false,\"soilDry\":false},"
        "\"diag\":{\"rssi\":-62,\"uptime\":38211,\"fw\":\"0.1.0\"}}";

    TEST_ASSERT_EQUAL_STRING(expected, buf);
    TEST_ASSERT_EQUAL_size_t(strlen(expected), n);
}

void test_full_snapshot_braces_balance(void) {
    char buf[telemetry::kMaxJsonLen];
    telemetry::buildJson(buf, sizeof(buf), fullSnapshot());
    TEST_ASSERT_EQUAL_INT(0, braceBalance(buf));
}

// Both pH sources appear under distinct keys. The dashboard's Sensor type has a
// single `ph` field, so this is a deliberate divergence recorded in
// docs/integration/dashboard-contract.md rather than an oversight.
void test_both_ph_sources_published_separately(void) {
    char buf[telemetry::kMaxJsonLen];
    telemetry::buildJson(buf, sizeof(buf), fullSnapshot());
    TEST_ASSERT_TRUE(hasSubstring(buf, "\"phSoil\":6.80"));
    TEST_ASSERT_TRUE(hasSubstring(buf, "\"phWater\":7.10"));
    TEST_ASSERT_FALSE(hasSubstring(buf, "\"ph\":"));
}

// ---------------------------------------------------------------------------
// Omission of absent fields
// ---------------------------------------------------------------------------

// The important structural case: with nothing present, `readings` must be an
// empty object with no stray comma. This is where hand-rolled JSON usually
// breaks.
void test_empty_snapshot_produces_valid_json(void) {
    telemetry::Snapshot s;
    s.sensorId = "AGS-001";
    s.firmware = "0.1.0";

    char buf[telemetry::kMaxJsonLen];
    const size_t n = telemetry::buildJson(buf, sizeof(buf), s);

    const char* expected =
        "{\"v\":1,\"sensorId\":\"AGS-001\",\"readings\":{},"
        "\"quality\":{\"npkEstimated\":true,\"stabilising\":false,\"soilDry\":false},"
        "\"diag\":{\"uptime\":0,\"fw\":\"0.1.0\"}}";

    TEST_ASSERT_EQUAL_STRING(expected, buf);
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_EQUAL_INT(0, braceBalance(buf));
}

// An unplugged 4-in-1 board must not report pH 0.0 — that is a plausible acid
// reading, and nothing downstream could tell it from a real one.
void test_absent_reading_is_omitted_not_zero(void) {
    telemetry::Snapshot s;
    s.sensorId = "AGS-001";
    s.firmware = "0.1.0";
    s.hasSoilTemperature = true;
    s.soilTemperature = 20.0f;
    // waterPh deliberately absent

    char buf[telemetry::kMaxJsonLen];
    telemetry::buildJson(buf, sizeof(buf), s);

    TEST_ASSERT_TRUE(hasSubstring(buf, "\"temperature\":20.0"));
    TEST_ASSERT_FALSE(hasSubstring(buf, "phWater"));
    TEST_ASSERT_FALSE(hasSubstring(buf, "\"waterPh\":0"));
}

void test_no_leading_comma_when_first_reading_absent(void) {
    telemetry::Snapshot s;
    s.sensorId = "A";
    s.firmware = "f";
    s.hasWaterLevel = true; // last field present, all earlier ones absent
    s.waterLevel = 12.0f;

    char buf[telemetry::kMaxJsonLen];
    telemetry::buildJson(buf, sizeof(buf), s);

    TEST_ASSERT_TRUE(hasSubstring(buf, "\"readings\":{\"waterLevel\":12}"));
}

void test_timestamp_omitted_without_ntp(void) {
    telemetry::Snapshot s;
    s.sensorId = "A";
    s.firmware = "f";
    s.epoch = 0;

    char buf[telemetry::kMaxJsonLen];
    telemetry::buildJson(buf, sizeof(buf), s);
    TEST_ASSERT_FALSE(hasSubstring(buf, "\"ts\":"));
}

void test_timestamp_present_when_synced(void) {
    telemetry::Snapshot s;
    s.sensorId = "A";
    s.firmware = "f";
    s.epoch = 1753900000UL;

    char buf[telemetry::kMaxJsonLen];
    telemetry::buildJson(buf, sizeof(buf), s);
    TEST_ASSERT_TRUE(hasSubstring(buf, "\"ts\":1753900000"));
}

void test_rssi_omitted_when_offline(void) {
    telemetry::Snapshot s;
    s.sensorId = "A";
    s.firmware = "f";
    s.hasRssi = false;

    char buf[telemetry::kMaxJsonLen];
    telemetry::buildJson(buf, sizeof(buf), s);
    TEST_ASSERT_FALSE(hasSubstring(buf, "rssi"));
    TEST_ASSERT_TRUE(hasSubstring(buf, "\"diag\":{\"uptime\":0"));
}

// ---------------------------------------------------------------------------
// Quality flags
// ---------------------------------------------------------------------------

// These flags are the honest-reporting mechanism and must always be present,
// never omitted, so a consumer cannot accidentally treat their absence as false.
void test_quality_flags_always_present(void) {
    telemetry::Snapshot s;
    s.sensorId = "A";
    s.firmware = "f";
    s.npkEstimated = true;
    s.stabilising = true;
    s.soilDry = true;

    char buf[telemetry::kMaxJsonLen];
    telemetry::buildJson(buf, sizeof(buf), s);

    TEST_ASSERT_TRUE(hasSubstring(
        buf, "\"quality\":{\"npkEstimated\":true,\"stabilising\":true,\"soilDry\":true}"));
}

void test_npk_estimated_false_is_emitted(void) {
    telemetry::Snapshot s;
    s.sensorId = "A";
    s.firmware = "f";
    s.npkEstimated = false; // coefficients have been calibrated

    char buf[telemetry::kMaxJsonLen];
    telemetry::buildJson(buf, sizeof(buf), s);
    TEST_ASSERT_TRUE(hasSubstring(buf, "\"npkEstimated\":false"));
}

// ---------------------------------------------------------------------------
// Buffer safety
// ---------------------------------------------------------------------------

// A truncated document must be reported as failure, not sent. Half a JSON
// object is rejected by the server at best and misparsed at worst.
void test_small_buffer_reports_failure(void) {
    char buf[32];
    TEST_ASSERT_EQUAL_size_t(0, telemetry::buildJson(buf, sizeof(buf), fullSnapshot()));
}

void test_null_buffer_reports_failure(void) {
    TEST_ASSERT_EQUAL_size_t(0, telemetry::buildJson(nullptr, 100, fullSnapshot()));
}

void test_zero_capacity_reports_failure(void) {
    char buf[8];
    TEST_ASSERT_EQUAL_size_t(0, telemetry::buildJson(buf, 0, fullSnapshot()));
}

void test_default_capacity_fits_full_document(void) {
    char buf[telemetry::kMaxJsonLen];
    const size_t n = telemetry::buildJson(buf, sizeof(buf), fullSnapshot());
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_TRUE(n < telemetry::kMaxJsonLen);
}

void test_null_strings_do_not_crash(void) {
    telemetry::Snapshot s;
    s.sensorId = nullptr;
    s.firmware = nullptr;

    char buf[telemetry::kMaxJsonLen];
    const size_t n = telemetry::buildJson(buf, sizeof(buf), s);
    TEST_ASSERT_TRUE(n > 0);
    TEST_ASSERT_TRUE(hasSubstring(buf, "\"sensorId\":\"\""));
}

int main(int, char**) {
    UNITY_BEGIN();

    RUN_TEST(test_full_snapshot_exact_json);
    RUN_TEST(test_full_snapshot_braces_balance);
    RUN_TEST(test_both_ph_sources_published_separately);

    RUN_TEST(test_empty_snapshot_produces_valid_json);
    RUN_TEST(test_absent_reading_is_omitted_not_zero);
    RUN_TEST(test_no_leading_comma_when_first_reading_absent);
    RUN_TEST(test_timestamp_omitted_without_ntp);
    RUN_TEST(test_timestamp_present_when_synced);
    RUN_TEST(test_rssi_omitted_when_offline);

    RUN_TEST(test_quality_flags_always_present);
    RUN_TEST(test_npk_estimated_false_is_emitted);

    RUN_TEST(test_small_buffer_reports_failure);
    RUN_TEST(test_null_buffer_reports_failure);
    RUN_TEST(test_zero_capacity_reports_failure);
    RUN_TEST(test_default_capacity_fits_full_document);
    RUN_TEST(test_null_strings_do_not_crash);

    return UNITY_END();
}
