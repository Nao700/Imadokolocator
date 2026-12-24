#include "imdk/source.h"

#include <algorithm>
#include <cstring>

namespace imdk {

bool MemorySource::read(uint32_t off, void* dst, size_t n) {
    if (off > size_ || n > size_ - off) return false;
    std::memcpy(dst, p_ + off, n);
    return true;
}

FileSource::~FileSource() {
    if (f_) std::fclose(f_);
}

bool FileSource::open(const char* path) {
    if (f_) std::fclose(f_);
    size_ = 0;
    f_ = std::fopen(path, "rb");
    if (!f_) return false;
    long n = -1;
    if (std::fseek(f_, 0, SEEK_END) == 0) n = std::ftell(f_);
    if (n < 0) return false;
    size_ = static_cast<uint32_t>(n);
    return true;
}

bool FileSource::read(uint32_t off, void* dst, size_t n) {
    if (!f_ || off > size_ || n > size_ - off) return false;
    return std::fseek(f_, static_cast<long>(off), SEEK_SET) == 0 && std::fread(dst, 1, n, f_) == n;
}

bool Cursor::byte(uint8_t& out) {
    if (pos_ == len_) {
        if (next_ >= src_.size()) return false;
        len_ = std::min<size_t>(sizeof buf_, src_.size() - next_);
        pos_ = 0;
        if (!src_.read(next_, buf_, len_)) {
            len_ = 0;
            return false;
        }
        next_ += static_cast<uint32_t>(len_);
    }
    out = buf_[pos_++];
    return true;
}

bool Cursor::varint(uint32_t& out) {
    out = 0;
    for (int shift = 0; shift < 35; shift += 7) {
        uint8_t b;
        if (!byte(b)) return false;
        out |= static_cast<uint32_t>(b & 0x7F) << shift;
        if (!(b & 0x80)) return true;
    }
    return false;
}

bool Cursor::svarint(int32_t& out) {
    uint32_t n;
    if (!varint(n)) return false;
    out = static_cast<int32_t>((n >> 1) ^ (0u - (n & 1)));
    return true;
}

std::string read_cstr(ByteSource& src, uint32_t off) {
    std::string s;
    Cursor c(src, off);
    uint8_t b;
    while (c.byte(b)) {
        if (b == 0) return s;
        s.push_back(static_cast<char>(b));
    }
    return {};
}

}  // namespace imdk
