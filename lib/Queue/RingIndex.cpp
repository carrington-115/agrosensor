// SPDX-License-Identifier: MIT

#include "RingIndex.h"

namespace spool {

size_t RingIndex::push() {
    if (capacity_ == 0) {
        return kNoSlot;
    }

    const size_t slot = head_;
    head_ = (head_ + 1) % capacity_;

    if (count_ == capacity_) {
        // Full: this write lands on the oldest entry. count_ stays at capacity,
        // and because the tail is derived from head_ and count_, advancing
        // head_ has already advanced the tail past the entry we just destroyed.
        ++overwritten_;
    } else {
        ++count_;
    }
    return slot;
}

size_t RingIndex::peek() const {
    if (count_ == 0) {
        return kNoSlot;
    }
    // Tail is derived rather than stored, so there is no second index that can
    // disagree with the first after a restore.
    return (head_ + capacity_ - count_) % capacity_;
}

bool RingIndex::pop() {
    if (count_ == 0) {
        return false;
    }
    --count_;
    return true;
}

bool RingIndex::restore(size_t head, size_t count) {
    if (capacity_ == 0 || head >= capacity_ || count > capacity_) {
        return false;
    }
    head_ = head;
    count_ = count;
    return true;
}

} // namespace spool
