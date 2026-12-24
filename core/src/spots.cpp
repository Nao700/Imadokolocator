#include "imdk/spots.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "imdk/geo.h"

namespace imdk {

namespace {
constexpr uint32_t kHeaderSize = 24, kRecordSize = 24;
}

bool SpotData::open(ByteSource& src) {
    src_ = nullptr;
    uint8_t h[kHeaderSize];
    if (!src.read(0, h, sizeof h) || std::memcmp(h, "IMDKSPOT", 8) != 0 || le16(h + 8) != 1) return false;
    count_ = le32(h + 12);
    off_records_ = le32(h + 16);
    off_strings_ = le32(h + 20);
    if (off_records_ + uint64_t{count_} * kRecordSize > src.size() || off_strings_ >= src.size()) return false;
    src_ = &src;
    return true;
}

uint32_t SpotData::lower_bound(int64_t lat) {
    uint32_t lo = 0, hi = count_;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        uint8_t b[4];
        if (!src_->read(off_records_ + mid * kRecordSize, b, 4)) return count_;
        if (lei32(b) < lat)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

std::vector<Spot> SpotData::nearby(double lat, double lon, double radius_m, size_t max_count, unsigned type_mask) {
    struct Hit {
        double distance;
        uint32_t index;
    };
    std::vector<Spot> out;
    if (!src_ || !(std::fabs(lat) <= 90) || !(std::fabs(lon) <= 180)) return out;

    const int64_t q = to_micro(lat), dlat = to_micro(std::min(radius_m / 111000.0, 180.0));
    const uint32_t end = lower_bound(q + dlat + 1);
    std::vector<Hit> hits;
    uint8_t b[kRecordSize];
    for (uint32_t i = lower_bound(q - dlat); i < end; ++i) {
        if (!src_->read(off_records_ + i * kRecordSize, b, sizeof b)) break;
        if (b[8] > 31 || !(type_mask >> b[8] & 1)) continue;
        const double d = distance_m(lat, lon, from_micro(lei32(b)), from_micro(lei32(b + 4)));
        if (d <= radius_m) hits.push_back({d, i});
    }
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& c) {
        return a.distance != c.distance ? a.distance < c.distance : a.index < c.index;
    });
    if (hits.size() > max_count) hits.resize(max_count);

    // Names are read only for the spots that are returned.
    for (const Hit& h : hits) {
        if (!src_->read(off_records_ + h.index * kRecordSize, b, sizeof b)) break;
        Spot s;
        s.lat = from_micro(lei32(b));
        s.lon = from_micro(lei32(b + 4));
        s.type = static_cast<SpotType>(b[8]);
        s.points = b[9];
        s.alt_m = static_cast<int16_t>(le16(b + 10));
        s.ref = read_cstr(*src_, off_strings_ + le32(b + 12));
        s.name = read_cstr(*src_, off_strings_ + le32(b + 16));
        s.area = read_cstr(*src_, off_strings_ + le32(b + 20));
        s.distance_m = h.distance;
        s.bearing_deg = bearing_deg(lat, lon, s.lat, s.lon);
        out.push_back(std::move(s));
    }
    return out;
}

}  // namespace imdk
