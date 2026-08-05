// SPDX-License-Identifier: MIT
//
// SpoolStore — the LittleFS half of store-and-forward.
//
// Arduino-only. All the arithmetic that decides WHICH slot lives in RingIndex,
// which is pure and tested; this only moves bytes to and from flash.
//
// Layout, and why it is one file rather than sixty:
//
//   /spool.dat   SPOOL_SLOTS records of SPOOL_SLOT_BYTES each, at fixed
//                offsets. Record = [len-lo][len-hi][payload...]. Pre-allocated
//                once at first boot so a write is always a seek-and-overwrite,
//                never an extend.
//
//   /spool.idx   head, count, and a checksum. Rewritten after every push and
//                pop, because an index that survives the reading it points at
//                is the only thing that makes this survive a power cut.
//
// One file per slot would have been simpler to write and worse to run: LittleFS
// allocates per block, so sixty small files cost far more flash than one 30 KB
// file, and directory operations are the slow path.
//
// Flash wear: /spool.idx is rewritten roughly twice a minute. LittleFS
// wear-levels across the volume, and the file is a few bytes, so this is
// comfortable — but it is the busiest thing on the filesystem and worth
// remembering if the sampling interval is ever shortened dramatically.

#ifndef AGROSENSOR_SPOOL_STORE_H
#define AGROSENSOR_SPOOL_STORE_H

#if defined(ARDUINO)

#include <Arduino.h>

#include "RingIndex.h"

namespace spool {

class SpoolStore {
  public:
    SpoolStore(size_t slots, size_t slotBytes) : ring_(slots), slotBytes_(slotBytes) {}

    /// Mounts LittleFS, creates the spool if absent, and restores the index.
    ///
    /// Returns false if the filesystem is unusable. That is not fatal: the
    /// caller degrades to send-or-drop, which is what a node without a spool
    /// did before this existed.
    bool begin();

    /// Buffers one payload, evicting the oldest entry if the spool is full.
    bool push(const char* json, size_t len);

    /// Copies the oldest payload into `out`. Returns its length, or 0 when the
    /// spool is empty or the record is unreadable.
    ///
    /// Does NOT consume — the entry stays until pop(), because a publish can
    /// fail and an unacknowledged reading must not be lost.
    size_t peek(char* out, size_t cap);

    /// Drops the oldest entry and persists the new index.
    bool pop();

    bool ready() const { return mounted_; }
    size_t count() const { return ring_.count(); }
    bool empty() const { return ring_.empty(); }
    uint32_t overwritten() const { return ring_.overwritten(); }

  private:
    bool writeIndex();
    bool readIndex();
    bool allocate();

    RingIndex ring_;
    size_t slotBytes_;
    bool mounted_ = false;
};

} // namespace spool

#endif // ARDUINO
#endif // AGROSENSOR_SPOOL_STORE_H
