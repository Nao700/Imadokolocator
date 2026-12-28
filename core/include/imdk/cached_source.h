// Keeps the blocks that were read last, for sources that are slow to read in
// small pieces, such as a file on an SD card.
#pragma once

#include <cstring>
#include <vector>

#include "imdk/source.h"

namespace imdk {

class CachedSource : public ByteSource {
public:
    static constexpr uint32_t kBlock = 4096;

    // The base must outlive this object.
    CachedSource(ByteSource& base, size_t blocks) : base_(base), slots_(blocks ? blocks : 1) {}

    uint32_t size() const override { return base_.size(); }

    bool read(uint32_t off, void* dst, size_t n) override {
        if (off > size() || n > size() - off) return false;
        uint8_t* out = static_cast<uint8_t*>(dst);
        while (n) {
            const uint32_t within = off % kBlock;
            const size_t part = n < kBlock - within ? n : kBlock - within;
            const Slot* s = block(off / kBlock);
            if (!s) return false;
            std::memcpy(out, s->data.data() + within, part);
            out += part;
            off += static_cast<uint32_t>(part);
            n -= part;
        }
        return true;
    }

private:
    struct Slot {
        uint32_t number = 0, used = 0;  // used 0: empty
        std::vector<uint8_t> data;
    };

    const Slot* block(uint32_t number) {
        Slot* oldest = &slots_[0];
        for (Slot& s : slots_) {
            if (s.used && s.number == number) {
                s.used = tick();
                return &s;
            }
            if (s.used < oldest->used) oldest = &s;
        }
        const uint32_t start = number * kBlock, left = size() - start;
        oldest->used = 0;  // stays empty when the read fails
        oldest->data.resize(kBlock);
        if (!base_.read(start, oldest->data.data(), left < kBlock ? left : kBlock)) return nullptr;
        oldest->number = number;
        oldest->used = tick();
        return oldest;
    }

    uint32_t tick() {
        if (++clock_ == 0) {  // wrapped around: forget every block
            for (Slot& s : slots_) s.used = 0;
            clock_ = 1;
        }
        return clock_;
    }

    ByteSource& base_;
    std::vector<Slot> slots_;
    uint32_t clock_ = 0;
};

}  // namespace imdk
