#include "imdk/polygons.h"

#include <cstring>

namespace imdk {

namespace {
constexpr uint32_t kHeaderSize = 64, kRecordSize = 20, kRingSize = 28;

int64_t floor_div(int64_t a, int64_t b) { return a / b - (a % b != 0 && (a < 0) != (b < 0)); }
}  // namespace

bool PolygonFile::open(ByteSource& src, const char* magic) {
    src_ = nullptr;
    uint8_t h[kHeaderSize];
    if (!src.read(0, h, sizeof h) || std::memcmp(h, magic, 8) != 0 || le16(h + 8) != 1) return false;
    count_ = le32(h + 12);
    ring_count_ = le32(h + 16);
    lat0_ = lei32(h + 20);
    lon0_ = lei32(h + 24);
    cell_ = le32(h + 28);
    rows_ = le32(h + 32);
    cols_ = le32(h + 36);
    off_records_ = le32(h + 40);
    off_rings_ = le32(h + 44);
    off_grid_ = le32(h + 48);
    off_list_ = le32(h + 52);
    off_coords_ = le32(h + 56);
    off_strings_ = le32(h + 60);
    if (cell_ == 0) return false;
    // The tables must lie inside the file, so a truncated copy is refused here.
    const auto fits = [&](uint32_t off, uint64_t len) { return off + len <= src.size(); };
    if (!fits(off_records_, uint64_t{count_} * kRecordSize) || !fits(off_rings_, uint64_t{ring_count_} * kRingSize) ||
        rows_ > 100000 || cols_ > 100000 || !fits(off_grid_, (uint64_t{rows_} * cols_ + 1) * 4) ||
        off_list_ > src.size() || off_coords_ > src.size() || off_strings_ >= src.size())
        return false;
    src_ = &src;
    return true;
}

bool PolygonFile::ring(uint32_t i, Ring& r) {
    uint8_t b[kRingSize];
    if (i >= ring_count_ || !src_->read(off_rings_ + i * kRingSize, b, sizeof b)) return false;
    r = {le32(b), lei32(b + 4), lei32(b + 8), lei32(b + 12), lei32(b + 16), le32(b + 20), le32(b + 24)};
    return true;
}

bool PolygonFile::record(uint32_t i, Record& out) {
    uint8_t b[kRecordSize];
    if (i >= count_ || !src_->read(off_records_ + i * kRecordSize, b, sizeof b)) return false;
    out.code = le32(b);
    out.pref = read_cstr(*src_, off_strings_ + le32(b + 4));
    out.name = read_cstr(*src_, off_strings_ + le32(b + 8));
    out.number = read_cstr(*src_, off_strings_ + le32(b + 12));
    out.kind = b[16];
    return true;
}

void PolygonFile::cell_rings(int32_t lat, int32_t lon, int around, std::vector<uint32_t>& out) {
    out.clear();
    const int64_t row = floor_div(int64_t{lat} - lat0_, cell_), col = floor_div(int64_t{lon} - lon0_, cell_);
    for (int64_t r = row - around; r <= row + around; ++r) {
        for (int64_t c = col - around; c <= col + around; ++c) {
            if (r < 0 || c < 0 || r >= rows_ || c >= cols_) continue;
            uint8_t b[8];
            if (!src_->read(off_grid_ + static_cast<uint32_t>(r * cols_ + c) * 4, b, 8)) continue;
            const uint32_t end = le32(b + 4);
            for (uint32_t j = le32(b); j < end; ++j) {
                if (!src_->read(off_list_ + j * 4, b, 4)) break;
                out.push_back(le32(b));
            }
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
}

}  // namespace imdk
