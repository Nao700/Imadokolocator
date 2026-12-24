#include "imdk/parks.h"

namespace imdk {

namespace {

void sort_by_distance(std::vector<Spot>& v) {
    std::stable_sort(v.begin(), v.end(), [](const Spot& a, const Spot& b) { return a.distance_m < b.distance_m; });
}

}  // namespace

bool ParkData::open(ByteSource& src) {
    refs_.clear();
    if (!PolygonFile::open(src, "IMDKPARK")) return false;
    Record r;
    for (uint32_t i = 0; i < count_ && record(i, r); ++i) refs_.push_back({r.number, (r.code & 1) != 0});
    std::sort(refs_.begin(), refs_.end(), [](const Ref& a, const Ref& b) { return a.ref < b.ref; });
    return true;
}

const ParkData::Ref* ParkData::find(const std::string& ref) const {
    const auto it =
        std::lower_bound(refs_.begin(), refs_.end(), ref, [](const Ref& a, const std::string& b) { return a.ref < b; });
    return it != refs_.end() && it->ref == ref ? &*it : nullptr;
}

bool ParkData::has(const std::string& ref) const { return find(ref) != nullptr; }

bool ParkData::settled(const std::string& ref) const {
    const Ref* r = find(ref);
    return r && !r->changed;
}

std::vector<Spot> ParkData::nearby(double lat_deg, double lon_deg, double radius_m) {
    struct Found {
        uint32_t park;
        bool inside;
        Offset edge;
    };
    std::vector<Spot> out;
    if (!src_ || !(std::fabs(lat_deg) <= 90) || !(std::fabs(lon_deg) <= 180)) return out;
    const int32_t lat = to_micro(lat_deg), lon = to_micro(lon_deg);
    const double k = std::cos(lat_deg * kPi / 180.0);
    const double pad_lat = radius_m * 10, pad_lon = pad_lat / std::max(k, 0.01);  // 1 m < 10 micro-degrees

    std::vector<Found> found;
    Ring r;
    for (uint32_t ri = 0; ri < ring_count_; ++ri) {
        if (!ring(ri, r)) break;
        if (!r.contains(lat, lon, pad_lat, pad_lon)) continue;
        auto it = std::find_if(found.begin(), found.end(), [&](const Found& f) { return f.park == r.owner; });
        if (it == found.end()) it = found.insert(found.end(), {r.owner, false, {0, 0, HUGE_VAL}});
        bool odd = false;
        each_edge(r, [&](int32_t alat, int32_t alon, int32_t blat, int32_t blon) {
            if (crosses(lat, lon, alat, alon, blat, blon)) odd = !odd;
            const Offset o = nearest(lat, lon, k, alat, alon, blat, blon);
            if (o.distance < it->edge.distance) it->edge = o;
        });
        if (odd) it->inside = !it->inside;
    }
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.park < b.park; });

    Record rec;
    for (const Found& f : found) {
        if ((!f.inside && f.edge.distance > radius_m) || !record(f.park, rec)) continue;
        Spot s;
        s.type = kPota;
        s.ref = std::move(rec.number);
        s.name = std::move(rec.name);
        s.has_area = true;
        s.inside = f.inside;
        s.area_changed = (rec.code & 1) != 0;
        s.lat = lat_deg;
        s.lon = lon_deg;
        if (!f.inside) {
            s.lat += f.edge.y / kMetresPerMicro / 1000000;
            s.lon += f.edge.x / kMetresPerMicro / k / 1000000;
            s.distance_m = f.edge.distance;
            s.bearing_deg = bearing_deg(lat_deg, lon_deg, s.lat, s.lon);
        }
        out.push_back(std::move(s));
    }
    return out;
}

std::vector<Spot> parks_here(SpotData& spots, ParkData& parks, double lat, double lon) {
    std::vector<Spot> out = parks.nearby(lat, lon, kParkEdgeM);
    const size_t areas = out.size();
    for (Spot& s : spots.nearby(lat, lon, kPotaHereM, SIZE_MAX, kPotaMask)) {
        const bool listed = std::any_of(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(areas),
                                        [&](const Spot& a) { return a.ref == s.ref; });
        if (!listed && !parks.settled(s.ref)) out.push_back(std::move(s));
    }
    sort_by_distance(out);
    return out;
}

std::vector<Spot> around(SpotData& spots, ParkData& parks, double lat, double lon, double radius_m, size_t max_count,
                         unsigned type_mask) {
    std::vector<Spot> out;
    if (type_mask & kPotaMask) out = parks.nearby(lat, lon, radius_m);
    for (Spot& s : spots.nearby(lat, lon, radius_m, SIZE_MAX, type_mask))
        if (s.type != kPota || !parks.has(s.ref)) out.push_back(std::move(s));
    sort_by_distance(out);
    if (out.size() > max_count) out.resize(max_count);
    return out;
}

}  // namespace imdk
