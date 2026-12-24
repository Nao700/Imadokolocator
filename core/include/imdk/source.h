// Random-access byte sources for the offline data files.
//
// The core only ever asks for small ranges, so the same code works on a file
// held in memory (Windows, Android) and on an SD card (ESP32).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace imdk {

class ByteSource {
public:
    virtual ~ByteSource() = default;
    // Reads exactly n bytes at off. Returns false when the range is not available.
    virtual bool read(uint32_t off, void* dst, size_t n) = 0;
    virtual uint32_t size() const = 0;
};

// Does not own the memory.
class MemorySource : public ByteSource {
public:
    MemorySource(const void* data, uint32_t size) : p_(static_cast<const uint8_t*>(data)), size_(size) {}
    bool read(uint32_t off, void* dst, size_t n) override;
    uint32_t size() const override { return size_; }

private:
    const uint8_t* p_;
    uint32_t size_;
};

class FileSource : public ByteSource {
public:
    FileSource() = default;
    ~FileSource() override;
    FileSource(const FileSource&) = delete;
    FileSource& operator=(const FileSource&) = delete;

    bool open(const char* path);
    bool read(uint32_t off, void* dst, size_t n) override;
    uint32_t size() const override { return size_; }

private:
    std::FILE* f_ = nullptr;
    uint32_t size_ = 0;
};

// Sequential reader with a small buffer, for coordinates and strings.
class Cursor {
public:
    Cursor(ByteSource& src, uint32_t off) : src_(src), next_(off) {}
    bool byte(uint8_t& out);
    bool varint(uint32_t& out);
    // Zigzag-coded signed value.
    bool svarint(int32_t& out);

private:
    ByteSource& src_;
    uint32_t next_;
    size_t pos_ = 0, len_ = 0;
    uint8_t buf_[256];
};

// Little-endian fields, independent of the host's byte order and alignment.
inline uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
inline uint32_t le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 |
           static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24;
}
inline int32_t lei32(const uint8_t* p) { return static_cast<int32_t>(le32(p)); }

// NUL-terminated UTF-8 string. Returns an empty string when it is unreadable.
std::string read_cstr(ByteSource& src, uint32_t off);

}  // namespace imdk
