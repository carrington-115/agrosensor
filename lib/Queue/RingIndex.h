// SPDX-License-Identifier: MIT
//
// RingIndex — which slot to write, which slot to send, and what to drop.
//
// Pure: no filesystem, no Arduino.h, no globals. SpoolStore does the LittleFS
// I/O; every decision about *where* lives here, where it can be tested.
//
// The policy, and why:
//
//   OVERWRITE THE OLDEST WHEN FULL. The alternative — refusing new readings
//   once the spool fills — means a node that loses its uplink stops recording
//   the present in order to preserve the past. For a field sensor that is
//   backwards: the most recent hour is what anyone will actually look at when
//   the link comes back. Losing the oldest entry is a real loss, so it is
//   counted (`overwritten()`) rather than hidden, and a climbing count is the
//   signal that the uplink is not keeping up.
//
//   FIFO drain. Entries leave oldest-first so the replayed series is in order
//   and each carries its own timestamp. See dashboard-contract.md.
//
// The index survives reboot via restore(), because a spool that forgets its
// contents on power loss is not store-and-forward.

#ifndef AGROSENSOR_RING_INDEX_H
#define AGROSENSOR_RING_INDEX_H

#include <stddef.h>
#include <stdint.h>

namespace spool {

/// Returned when there is no slot to give: the ring is empty, or degenerate.
constexpr size_t kNoSlot = static_cast<size_t>(-1);

class RingIndex {
  public:
    /// A capacity of 0 is legal and permanently empty — a node built without a
    /// spool degrades to send-or-drop rather than misbehaving.
    explicit RingIndex(size_t capacity) : capacity_(capacity) {}

    /// Claims the next write slot, evicting the oldest entry if full.
    /// Returns kNoSlot only for a zero-capacity ring.
    size_t push();

    /// The oldest occupied slot, or kNoSlot when empty. Does not consume.
    size_t peek() const;

    /// Drops the oldest entry. Returns false when there was nothing to drop.
    ///
    /// Separate from peek() on purpose: a publish can fail, and an entry must
    /// not leave the spool until the server has actually accepted it.
    bool pop();

    /// Restores persisted state. Rejects impossible values — a corrupt or
    /// truncated header must leave an empty ring rather than an index pointing
    /// into nothing.
    bool restore(size_t head, size_t count);

    size_t head() const { return head_; }
    size_t count() const { return count_; }
    size_t capacity() const { return capacity_; }
    bool empty() const { return count_ == 0; }
    bool full() const { return capacity_ != 0 && count_ == capacity_; }

    /// Entries destroyed to make room since boot. Diagnostic only.
    uint32_t overwritten() const { return overwritten_; }

  private:
    size_t capacity_;
    size_t head_ = 0; ///< next slot to write
    size_t count_ = 0;
    uint32_t overwritten_ = 0;
};

} // namespace spool

#endif // AGROSENSOR_RING_INDEX_H
