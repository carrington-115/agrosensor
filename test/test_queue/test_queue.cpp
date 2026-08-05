// SPDX-License-Identifier: MIT
//
// Host-side tests for lib/Queue. Run with: pio test -e native
//
// Store-and-forward is the feature nobody notices until an outage, and then it
// is the only thing that matters. Every failure mode here is silent on the
// bench and expensive in the field: readings replayed out of order, an index
// that survives a reboot pointing at the wrong slot, or a full spool that
// quietly stops recording.

#include <unity.h>

#include "RingIndex.h"

void setUp(void) {}
void tearDown(void) {}

// ---------------------------------------------------------------------------
// Empty and basic
// ---------------------------------------------------------------------------

void test_new_ring_is_empty(void) {
    const spool::RingIndex r(8);
    TEST_ASSERT_TRUE(r.empty());
    TEST_ASSERT_FALSE(r.full());
    TEST_ASSERT_EQUAL_size_t(0, r.count());
    TEST_ASSERT_EQUAL_size_t(8, r.capacity());
    TEST_ASSERT_EQUAL_size_t(spool::kNoSlot, r.peek());
}

void test_pop_on_empty_reports_failure(void) {
    spool::RingIndex r(8);
    TEST_ASSERT_FALSE(r.pop());
    TEST_ASSERT_TRUE(r.empty());
}

void test_push_then_peek_returns_the_same_slot(void) {
    spool::RingIndex r(8);
    const size_t slot = r.push();
    TEST_ASSERT_EQUAL_size_t(0, slot);
    TEST_ASSERT_EQUAL_size_t(slot, r.peek());
    TEST_ASSERT_EQUAL_size_t(1, r.count());
}

void test_peek_does_not_consume(void) {
    // A publish can fail. An entry must stay put until the server accepts it,
    // so peek and pop are separate operations.
    spool::RingIndex r(8);
    r.push();
    TEST_ASSERT_EQUAL_size_t(r.peek(), r.peek());
    TEST_ASSERT_EQUAL_size_t(1, r.count());
}

// ---------------------------------------------------------------------------
// FIFO ordering
// ---------------------------------------------------------------------------

void test_entries_drain_oldest_first(void) {
    // Replay order is the contract: buffered readings carry their original ts,
    // and a consumer receiving them out of order sees the series go backwards.
    spool::RingIndex r(8);
    for (size_t i = 0; i < 5; ++i) {
        TEST_ASSERT_EQUAL_size_t(i, r.push());
    }
    for (size_t i = 0; i < 5; ++i) {
        TEST_ASSERT_EQUAL_size_t(i, r.peek());
        TEST_ASSERT_TRUE(r.pop());
    }
    TEST_ASSERT_TRUE(r.empty());
}

void test_slots_wrap_around_capacity(void) {
    spool::RingIndex r(4);
    for (size_t i = 0; i < 4; ++i) {
        r.push();
        r.pop();
    }
    TEST_ASSERT_TRUE(r.empty());
    TEST_ASSERT_EQUAL_size_t(0, r.push()); // wrapped back to the start
}

void test_interleaved_push_and_pop_stay_in_order(void) {
    spool::RingIndex r(4);
    r.push(); // 0
    r.push(); // 1
    TEST_ASSERT_EQUAL_size_t(0, r.peek());
    r.pop();
    TEST_ASSERT_EQUAL_size_t(1, r.peek());
    TEST_ASSERT_EQUAL_size_t(2, r.push());
    r.pop();
    TEST_ASSERT_EQUAL_size_t(2, r.peek());
}

// ---------------------------------------------------------------------------
// Full ring — the policy that matters
// ---------------------------------------------------------------------------

void test_ring_reports_full_at_capacity(void) {
    spool::RingIndex r(3);
    r.push();
    r.push();
    TEST_ASSERT_FALSE(r.full());
    r.push();
    TEST_ASSERT_TRUE(r.full());
    TEST_ASSERT_EQUAL_size_t(3, r.count());
}

void test_full_ring_keeps_accepting_writes(void) {
    // The node must not stop recording the present in order to preserve the
    // past. A full spool overwrites; it never refuses.
    spool::RingIndex r(3);
    for (size_t i = 0; i < 10; ++i) {
        TEST_ASSERT_NOT_EQUAL(spool::kNoSlot, r.push());
    }
    TEST_ASSERT_EQUAL_size_t(3, r.count());
}

void test_overwrite_evicts_the_oldest(void) {
    spool::RingIndex r(3);
    r.push(); // slot 0, oldest
    r.push(); // slot 1
    r.push(); // slot 2
    TEST_ASSERT_EQUAL_size_t(0, r.peek());

    const size_t slot = r.push(); // must land on slot 0 and evict it
    TEST_ASSERT_EQUAL_size_t(0, slot);
    TEST_ASSERT_EQUAL_size_t(3, r.count());
    TEST_ASSERT_EQUAL_size_t(1, r.peek()); // slot 1 is now oldest
}

void test_overwrites_are_counted_not_hidden(void) {
    // A climbing count is the signal that the uplink cannot keep up. Silently
    // dropping data is how an outage becomes invisible.
    spool::RingIndex r(3);
    for (size_t i = 0; i < 3; ++i) {
        r.push();
    }
    TEST_ASSERT_EQUAL_UINT32(0, r.overwritten());
    r.push();
    r.push();
    TEST_ASSERT_EQUAL_UINT32(2, r.overwritten());
}

void test_draining_a_wrapped_full_ring_stays_in_order(void) {
    spool::RingIndex r(3);
    for (size_t i = 0; i < 5; ++i) {
        r.push(); // slots 0,1,2 then overwrite 0,1
    }
    // Oldest survivor is slot 2, then the two overwritten slots in write order.
    TEST_ASSERT_EQUAL_size_t(2, r.peek());
    r.pop();
    TEST_ASSERT_EQUAL_size_t(0, r.peek());
    r.pop();
    TEST_ASSERT_EQUAL_size_t(1, r.peek());
    r.pop();
    TEST_ASSERT_TRUE(r.empty());
}

// ---------------------------------------------------------------------------
// Persistence across reboot
// ---------------------------------------------------------------------------

void test_restore_reinstates_position(void) {
    // A spool that forgets its contents on power loss is not store-and-forward.
    spool::RingIndex r(8);
    TEST_ASSERT_TRUE(r.restore(5, 3));
    TEST_ASSERT_EQUAL_size_t(5, r.head());
    TEST_ASSERT_EQUAL_size_t(3, r.count());
    TEST_ASSERT_EQUAL_size_t(2, r.peek()); // 5 - 3
}

void test_restore_handles_a_wrapped_tail(void) {
    spool::RingIndex r(8);
    TEST_ASSERT_TRUE(r.restore(1, 3));
    TEST_ASSERT_EQUAL_size_t(6, r.peek()); // (1 + 8 - 3) % 8
}

void test_restore_rejects_impossible_state(void) {
    // A corrupt or truncated header must leave an empty ring, not an index
    // pointing into nothing.
    spool::RingIndex r(8);
    TEST_ASSERT_FALSE(r.restore(8, 0));  // head past the end
    TEST_ASSERT_FALSE(r.restore(99, 1)); // far past the end
    TEST_ASSERT_FALSE(r.restore(0, 9));  // more entries than slots
    TEST_ASSERT_TRUE(r.empty());
    TEST_ASSERT_EQUAL_size_t(spool::kNoSlot, r.peek());
}

void test_restore_accepts_a_full_ring(void) {
    spool::RingIndex r(8);
    TEST_ASSERT_TRUE(r.restore(0, 8));
    TEST_ASSERT_TRUE(r.full());
    TEST_ASSERT_EQUAL_size_t(0, r.peek());
}

// ---------------------------------------------------------------------------
// Degenerate capacity
// ---------------------------------------------------------------------------

void test_zero_capacity_ring_is_permanently_empty(void) {
    // A build without a spool degrades to send-or-drop. It must not divide by
    // zero or hand out a slot that does not exist.
    spool::RingIndex r(0);
    TEST_ASSERT_EQUAL_size_t(spool::kNoSlot, r.push());
    TEST_ASSERT_EQUAL_size_t(spool::kNoSlot, r.peek());
    TEST_ASSERT_FALSE(r.pop());
    TEST_ASSERT_TRUE(r.empty());
    TEST_ASSERT_FALSE(r.full());
    TEST_ASSERT_FALSE(r.restore(0, 0));
}

void test_single_slot_ring_works(void) {
    spool::RingIndex r(1);
    TEST_ASSERT_EQUAL_size_t(0, r.push());
    TEST_ASSERT_TRUE(r.full());
    TEST_ASSERT_EQUAL_size_t(0, r.push());
    TEST_ASSERT_EQUAL_UINT32(1, r.overwritten());
    TEST_ASSERT_EQUAL_size_t(0, r.peek());
    TEST_ASSERT_TRUE(r.pop());
    TEST_ASSERT_TRUE(r.empty());
}

int main(int, char**) {
    UNITY_BEGIN();

    RUN_TEST(test_new_ring_is_empty);
    RUN_TEST(test_pop_on_empty_reports_failure);
    RUN_TEST(test_push_then_peek_returns_the_same_slot);
    RUN_TEST(test_peek_does_not_consume);

    RUN_TEST(test_entries_drain_oldest_first);
    RUN_TEST(test_slots_wrap_around_capacity);
    RUN_TEST(test_interleaved_push_and_pop_stay_in_order);

    RUN_TEST(test_ring_reports_full_at_capacity);
    RUN_TEST(test_full_ring_keeps_accepting_writes);
    RUN_TEST(test_overwrite_evicts_the_oldest);
    RUN_TEST(test_overwrites_are_counted_not_hidden);
    RUN_TEST(test_draining_a_wrapped_full_ring_stays_in_order);

    RUN_TEST(test_restore_reinstates_position);
    RUN_TEST(test_restore_handles_a_wrapped_tail);
    RUN_TEST(test_restore_rejects_impossible_state);
    RUN_TEST(test_restore_accepts_a_full_ring);

    RUN_TEST(test_zero_capacity_ring_is_permanently_empty);
    RUN_TEST(test_single_slot_ring_works);

    return UNITY_END();
}
