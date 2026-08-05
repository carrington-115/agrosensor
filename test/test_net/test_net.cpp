// SPDX-License-Identifier: MIT
//
// Host-side tests for lib/Net. Run with: pio test -e native
//
// The socket code is not tested here and never will be — it has no decisions in
// it. What is tested is everything that decides what a failure *means*, because
// getting that wrong is silent: a node that treats a permanent rejection as
// retryable fills its spool with a payload the server will never accept, and
// pushes out readings that would have been delivered.

#include <unity.h>

#include "Backoff.h"
#include "NetTypes.h"

void setUp(void) {}
void tearDown(void) {}

// ---------------------------------------------------------------------------
// Status classification
// ---------------------------------------------------------------------------

void test_2xx_is_success(void) {
    TEST_ASSERT_EQUAL(net::PublishError::None, net::classifyStatus(200));
    TEST_ASSERT_EQUAL(net::PublishError::None, net::classifyStatus(201));
    TEST_ASSERT_EQUAL(net::PublishError::None, net::classifyStatus(202));
    TEST_ASSERT_EQUAL(net::PublishError::None, net::classifyStatus(204));
    TEST_ASSERT_EQUAL(net::PublishError::None, net::classifyStatus(299));
}

void test_negative_client_codes_are_transport_failures(void) {
    // ESP8266HTTPClient signals connect/DNS/socket failures with negative
    // codes. Nothing reached a server, so nothing was rejected.
    TEST_ASSERT_EQUAL(net::PublishError::Transport, net::classifyStatus(-1));
    TEST_ASSERT_EQUAL(net::PublishError::Transport, net::classifyStatus(-1000));
}

void test_read_timeout_is_distinguished_from_connect_failure(void) {
    // -11 is HTTPC_ERROR_READ_TIMEOUT. Worth its own error: "connected but the
    // server never answered" points at the endpoint, while a plain connect
    // failure points at DNS, the AP or the URL. Both retryable, different fix.
    TEST_ASSERT_EQUAL(net::PublishError::Timeout, net::classifyStatus(-11));
    TEST_ASSERT_TRUE(net::retryable(net::classifyStatus(-11)));
}

void test_4xx_is_rejected(void) {
    TEST_ASSERT_EQUAL(net::PublishError::Rejected, net::classifyStatus(400));
    TEST_ASSERT_EQUAL(net::PublishError::Rejected, net::classifyStatus(401));
    TEST_ASSERT_EQUAL(net::PublishError::Rejected, net::classifyStatus(403));
    TEST_ASSERT_EQUAL(net::PublishError::Rejected, net::classifyStatus(404));
    TEST_ASSERT_EQUAL(net::PublishError::Rejected, net::classifyStatus(422));
}

void test_408_and_429_are_retryable_despite_being_4xx(void) {
    // The one place the 4xx/5xx split is the wrong rule. Both mean "come back
    // later", and treating them as permanent would drop good readings — a 429
    // in particular is the server asking us to back off, not refusing the data.
    TEST_ASSERT_EQUAL(net::PublishError::ServerError, net::classifyStatus(408));
    TEST_ASSERT_EQUAL(net::PublishError::ServerError, net::classifyStatus(429));
    TEST_ASSERT_TRUE(net::retryable(net::classifyStatus(408)));
    TEST_ASSERT_TRUE(net::retryable(net::classifyStatus(429)));
}

void test_5xx_is_server_error(void) {
    TEST_ASSERT_EQUAL(net::PublishError::ServerError, net::classifyStatus(500));
    TEST_ASSERT_EQUAL(net::PublishError::ServerError, net::classifyStatus(502));
    TEST_ASSERT_EQUAL(net::PublishError::ServerError, net::classifyStatus(503));
    TEST_ASSERT_EQUAL(net::PublishError::ServerError, net::classifyStatus(599));
}

void test_1xx_and_3xx_are_not_mistaken_for_success(void) {
    // We do not follow redirects. A 301 is not a delivered reading.
    TEST_ASSERT_NOT_EQUAL(net::PublishError::None, net::classifyStatus(100));
    TEST_ASSERT_NOT_EQUAL(net::PublishError::None, net::classifyStatus(301));
    TEST_ASSERT_NOT_EQUAL(net::PublishError::None, net::classifyStatus(302));
}

void test_status_boundaries(void) {
    TEST_ASSERT_NOT_EQUAL(net::PublishError::None, net::classifyStatus(199));
    TEST_ASSERT_EQUAL(net::PublishError::None, net::classifyStatus(200));
    TEST_ASSERT_EQUAL(net::PublishError::None, net::classifyStatus(299));
    TEST_ASSERT_NOT_EQUAL(net::PublishError::None, net::classifyStatus(300));
}

// ---------------------------------------------------------------------------
// Retry policy
// ---------------------------------------------------------------------------

void test_transient_failures_are_retryable(void) {
    TEST_ASSERT_TRUE(net::retryable(net::PublishError::Offline));
    TEST_ASSERT_TRUE(net::retryable(net::PublishError::Transport));
    TEST_ASSERT_TRUE(net::retryable(net::PublishError::Timeout));
    TEST_ASSERT_TRUE(net::retryable(net::PublishError::ServerError));
}

void test_permanent_failures_are_not_spooled(void) {
    // Each of these produces the identical result on every retry. Keeping them
    // costs a slot that a future reading needs.
    TEST_ASSERT_FALSE(net::retryable(net::PublishError::Rejected));
    TEST_ASSERT_FALSE(net::retryable(net::PublishError::TooLarge));
    TEST_ASSERT_FALSE(net::retryable(net::PublishError::NotConfigured));
}

void test_success_is_not_retryable(void) {
    TEST_ASSERT_FALSE(net::retryable(net::PublishError::None));
}

void test_error_name_never_null(void) {
    const net::PublishError all[] = {
        net::PublishError::None,      net::PublishError::NotConfigured,
        net::PublishError::Offline,   net::PublishError::Transport,
        net::PublishError::Timeout,   net::PublishError::Rejected,
        net::PublishError::ServerError, net::PublishError::TooLarge,
    };
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); ++i) {
        TEST_ASSERT_NOT_NULL(net::errorName(all[i]));
    }
    TEST_ASSERT_NOT_NULL(net::errorName(static_cast<net::PublishError>(200)));
}

void test_publish_result_defaults_to_failure(void) {
    // A default-constructed result must never read as success, or a transport
    // that forgets to set it reports delivery that never happened.
    const net::PublishResult r;
    TEST_ASSERT_FALSE(r.ok());
}

// ---------------------------------------------------------------------------
// Epoch plausibility
// ---------------------------------------------------------------------------

void test_zero_epoch_is_not_plausible(void) {
    // The boot value. Publishing it would stamp every pre-sync reading with
    // 1970, which is worse than omitting ts entirely.
    TEST_ASSERT_FALSE(net::epochIsPlausible(0));
}

void test_pre_2020_epoch_is_rejected(void) {
    TEST_ASSERT_FALSE(net::epochIsPlausible(1));
    TEST_ASSERT_FALSE(net::epochIsPlausible(1000000000UL)); // 2001
    TEST_ASSERT_FALSE(net::epochIsPlausible(net::kMinPlausibleEpoch - 1));
}

void test_synced_epoch_is_accepted(void) {
    TEST_ASSERT_TRUE(net::epochIsPlausible(net::kMinPlausibleEpoch));
    TEST_ASSERT_TRUE(net::epochIsPlausible(1753900000UL)); // 2025
}

// ---------------------------------------------------------------------------
// Backoff
// ---------------------------------------------------------------------------

void test_first_retry_waits_the_base_delay(void) {
    TEST_ASSERT_EQUAL_UINT32(1000, net::backoffDelayMs(0, 1000, 60000));
}

void test_backoff_doubles_per_attempt(void) {
    TEST_ASSERT_EQUAL_UINT32(2000, net::backoffDelayMs(1, 1000, 60000));
    TEST_ASSERT_EQUAL_UINT32(4000, net::backoffDelayMs(2, 1000, 60000));
    TEST_ASSERT_EQUAL_UINT32(8000, net::backoffDelayMs(3, 1000, 60000));
    TEST_ASSERT_EQUAL_UINT32(16000, net::backoffDelayMs(4, 1000, 60000));
    TEST_ASSERT_EQUAL_UINT32(32000, net::backoffDelayMs(5, 1000, 60000));
}

void test_backoff_clamps_at_max(void) {
    TEST_ASSERT_EQUAL_UINT32(60000, net::backoffDelayMs(6, 1000, 60000));
    TEST_ASSERT_EQUAL_UINT32(60000, net::backoffDelayMs(10, 1000, 60000));
}

void test_backoff_never_overflows_to_zero(void) {
    // A node offline for a week keeps waiting the cap. Wrapping to 0 here would
    // turn a backoff into a tight retry loop against a server that is already
    // in trouble.
    for (uint32_t attempt = 0; attempt < 64; ++attempt) {
        const uint32_t d = net::backoffDelayMs(attempt, 1000, 60000);
        TEST_ASSERT_GREATER_OR_EQUAL_UINT32(1000, d);
        TEST_ASSERT_LESS_OR_EQUAL_UINT32(60000, d);
    }
}

void test_backoff_handles_max_below_base(void) {
    // Misconfiguration must not produce a delay longer than the stated cap.
    TEST_ASSERT_EQUAL_UINT32(5000, net::backoffDelayMs(0, 5000, 1000));
    TEST_ASSERT_EQUAL_UINT32(5000, net::backoffDelayMs(9, 5000, 1000));
}

int main(int, char**) {
    UNITY_BEGIN();

    RUN_TEST(test_2xx_is_success);
    RUN_TEST(test_negative_client_codes_are_transport_failures);
    RUN_TEST(test_read_timeout_is_distinguished_from_connect_failure);
    RUN_TEST(test_4xx_is_rejected);
    RUN_TEST(test_408_and_429_are_retryable_despite_being_4xx);
    RUN_TEST(test_5xx_is_server_error);
    RUN_TEST(test_1xx_and_3xx_are_not_mistaken_for_success);
    RUN_TEST(test_status_boundaries);

    RUN_TEST(test_transient_failures_are_retryable);
    RUN_TEST(test_permanent_failures_are_not_spooled);
    RUN_TEST(test_success_is_not_retryable);
    RUN_TEST(test_error_name_never_null);
    RUN_TEST(test_publish_result_defaults_to_failure);

    RUN_TEST(test_zero_epoch_is_not_plausible);
    RUN_TEST(test_pre_2020_epoch_is_rejected);
    RUN_TEST(test_synced_epoch_is_accepted);

    RUN_TEST(test_first_retry_waits_the_base_delay);
    RUN_TEST(test_backoff_doubles_per_attempt);
    RUN_TEST(test_backoff_clamps_at_max);
    RUN_TEST(test_backoff_never_overflows_to_zero);
    RUN_TEST(test_backoff_handles_max_below_base);

    return UNITY_END();
}
