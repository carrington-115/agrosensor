// SPDX-License-Identifier: MIT

#include "SpoolStore.h"

#if defined(ARDUINO)

#include <LittleFS.h>

namespace spool {

namespace {

constexpr const char* kDataPath = "/spool.dat";
constexpr const char* kIndexPath = "/spool.idx";

/// Bumped if the on-flash layout ever changes, so an old spool is discarded
/// rather than misread as a new one.
constexpr uint32_t kIndexMagic = 0x41475331; // "AGS1"

/// Bytes of length prefix in front of each record.
constexpr size_t kLenPrefix = 2;

struct IndexRecord {
    uint32_t magic;
    uint32_t head;
    uint32_t count;
    uint32_t check; ///< magic ^ head ^ count, so a torn write is detectable
};

} // namespace

bool SpoolStore::begin() {
    if (!LittleFS.begin()) {
        // A fresh chip has no filesystem at all. Formatting once is correct;
        // failing after that is a real fault and the caller degrades.
        if (!LittleFS.format() || !LittleFS.begin()) {
            return false;
        }
    }
    mounted_ = true;

    if (!allocate()) {
        mounted_ = false;
        return false;
    }

    // A spool whose index is missing or corrupt is treated as empty rather than
    // guessed at. Losing buffered readings is bad; replaying whatever bytes
    // happen to be in a slot is worse.
    if (!readIndex()) {
        writeIndex();
    }
    return true;
}

bool SpoolStore::allocate() {
    if (LittleFS.exists(kDataPath)) {
        return true;
    }

    // Pre-size the file once so every later write is a seek-and-overwrite.
    // Extending a file mid-write is where LittleFS costs the most, and doing it
    // on the first publish of every boot would be a latency surprise.
    File f = LittleFS.open(kDataPath, "w");
    if (!f) {
        return false;
    }

    uint8_t zeros[64] = {0};
    size_t remaining = ring_.capacity() * slotBytes_;
    while (remaining > 0) {
        const size_t chunk = remaining < sizeof(zeros) ? remaining : sizeof(zeros);
        if (f.write(zeros, chunk) != chunk) {
            f.close();
            return false;
        }
        remaining -= chunk;
        yield(); // 30 KB is a long time to hold the CPU on an ESP8266
    }
    f.close();
    return true;
}

bool SpoolStore::push(const char* json, size_t len) {
    if (!mounted_ || json == nullptr || len == 0 || len + kLenPrefix > slotBytes_) {
        return false;
    }

    const size_t slot = ring_.push();
    if (slot == kNoSlot) {
        return false;
    }

    File f = LittleFS.open(kDataPath, "r+");
    if (!f) {
        return false;
    }
    if (!f.seek(slot * slotBytes_, SeekSet)) {
        f.close();
        return false;
    }

    const uint8_t prefix[kLenPrefix] = {static_cast<uint8_t>(len & 0xFF),
                                        static_cast<uint8_t>(len >> 8)};
    const bool ok = f.write(prefix, kLenPrefix) == kLenPrefix &&
                    f.write(reinterpret_cast<const uint8_t*>(json), len) == len;
    f.close();

    // Index last. If power is lost between the record and the index, the entry
    // is simply not there on reboot — which is a lost reading, not a corrupt
    // spool. The other order would hand out an index entry pointing at bytes
    // that were never written.
    return ok && writeIndex();
}

size_t SpoolStore::peek(char* out, size_t cap) {
    if (!mounted_ || out == nullptr || cap == 0) {
        return 0;
    }

    const size_t slot = ring_.peek();
    if (slot == kNoSlot) {
        return 0;
    }

    File f = LittleFS.open(kDataPath, "r");
    if (!f) {
        return 0;
    }
    if (!f.seek(slot * slotBytes_, SeekSet)) {
        f.close();
        return 0;
    }

    uint8_t prefix[kLenPrefix] = {0};
    if (f.read(prefix, kLenPrefix) != kLenPrefix) {
        f.close();
        return 0;
    }
    const size_t len = static_cast<size_t>(prefix[0]) | (static_cast<size_t>(prefix[1]) << 8);

    if (len == 0 || len + kLenPrefix > slotBytes_ || len >= cap) {
        f.close();
        return 0;
    }

    const size_t got = f.read(reinterpret_cast<uint8_t*>(out), len);
    f.close();

    if (got != len) {
        return 0;
    }
    out[len] = '\0';
    return len;
}

bool SpoolStore::pop() {
    if (!mounted_ || !ring_.pop()) {
        return false;
    }
    // The record itself is left in place. Nothing reads a slot the index does
    // not point at, and erasing it would cost a flash write for no benefit.
    return writeIndex();
}

bool SpoolStore::writeIndex() {
    File f = LittleFS.open(kIndexPath, "w");
    if (!f) {
        return false;
    }
    IndexRecord rec;
    rec.magic = kIndexMagic;
    rec.head = static_cast<uint32_t>(ring_.head());
    rec.count = static_cast<uint32_t>(ring_.count());
    rec.check = rec.magic ^ rec.head ^ rec.count;

    const bool ok = f.write(reinterpret_cast<const uint8_t*>(&rec), sizeof(rec)) == sizeof(rec);
    f.close();
    return ok;
}

bool SpoolStore::readIndex() {
    File f = LittleFS.open(kIndexPath, "r");
    if (!f) {
        return false;
    }
    IndexRecord rec = {0, 0, 0, 0};
    const size_t got = f.read(reinterpret_cast<uint8_t*>(&rec), sizeof(rec));
    f.close();

    if (got != sizeof(rec) || rec.magic != kIndexMagic ||
        rec.check != (rec.magic ^ rec.head ^ rec.count)) {
        return false;
    }
    // RingIndex refuses impossible values itself, so a plausible-looking but
    // out-of-range index still lands us at empty rather than pointing into
    // nothing.
    return ring_.restore(rec.head, rec.count);
}

} // namespace spool

#endif // ARDUINO
