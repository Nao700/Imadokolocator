#include "imdk/l1s_map.h"

#include <cstring>
#include <utility>

namespace imdk {

namespace {
constexpr uint32_t kHeader = 32, kShape = 16, kRing = 24;

float degrees(int32_t milli) { return static_cast<float>(milli) / 1000; }
}  // namespace

bool L1sMap::open(ByteSource& src) {
    src_ = nullptr;
    uint8_t h[kHeader];
    if (!src.read(0, h, sizeof h) || std::memcmp(h, "IMDKLMAP", 8) != 0 || le16(h + 8) != 1) return false;
    shapes_ = le32(h + 12);
    rings_ = le32(h + 16);
    off_shapes_ = le32(h + 20);
    off_rings_ = le32(h + 24);
    off_coords_ = le32(h + 28);
    const uint64_t size = src.size();
    if (off_shapes_ + uint64_t{shapes_} * kShape > size || off_rings_ + uint64_t{rings_} * kRing > size ||
        off_coords_ > size)
        return false;
    src_ = &src;
    return true;
}

bool L1sMap::area(const AlertArea& a, MapShape& out) const {
    const uint8_t kind = static_cast<uint8_t>(a.kind);
    if (a.kind == AreaKind::InPrefecture) return shape(static_cast<uint8_t>(AreaKind::Prefecture), a.code, out);
    if (shape(kind, a.code, out)) return true;
    if (a.kind != AreaKind::City) return false;
    // Wards are drawn as their city, and "the other municipalities of" as the prefecture.
    const uint32_t city = city_of_ward(a.code);
    if (city != a.code && shape(kind, city, out)) return true;
    return shape(static_cast<uint8_t>(AreaKind::Prefecture), a.code / 1000, out);
}

bool L1sMap::shape(uint8_t kind, uint32_t code, MapShape& out) const {
    out.rings.clear();
    if (!src_) return false;
    uint32_t lo = 0, hi = shapes_;
    uint8_t s[kShape];
    const uint64_t wanted = uint64_t{kind} << 32 | code;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (!src_->read(off_shapes_ + mid * kShape, s, sizeof s)) return false;
        if ((uint64_t{s[0]} << 32 | le32(s + 4)) < wanted)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == shapes_ || !src_->read(off_shapes_ + lo * kShape, s, sizeof s) || s[0] != kind || le32(s + 4) != code)
        return false;
    const uint32_t first = le32(s + 8), count = le32(s + 12);
    if (first > rings_ || count > rings_ - first) return false;
    out.closed = s[1] != 0;
    for (uint32_t i = first; i < first + count; ++i) {
        uint8_t r[kRing];
        if (!src_->read(off_rings_ + i * kRing, r, sizeof r)) return false;
        const uint32_t offset = le32(r + 16), points = le32(r + 20);
        // Every point takes at least two bytes.
        if (offset > src_->size() - off_coords_ || points > (src_->size() - off_coords_ - offset) / 2) return false;
        MapRing ring = {degrees(lei32(r)), degrees(lei32(r + 4)), degrees(lei32(r + 8)), degrees(lei32(r + 12)), {}};
        ring.points.reserve(points);
        Cursor c(*src_, off_coords_ + offset);
        uint32_t lat = 0, lon = 0;  // unsigned: damaged data may overflow
        for (uint32_t k = 0; k < points; ++k) {
            int32_t dlat, dlon;
            if (!c.svarint(dlat) || !c.svarint(dlon)) return false;
            lat += static_cast<uint32_t>(dlat);
            lon += static_cast<uint32_t>(dlon);
            ring.points.push_back({degrees(static_cast<int32_t>(lat)), degrees(static_cast<int32_t>(lon))});
        }
        out.rings.push_back(std::move(ring));
    }
    return true;
}

}  // namespace imdk
