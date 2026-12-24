#include "imdk/muni.h"

namespace imdk {

bool MuniData::load(uint32_t i, Municipality& out) {
    Record r;
    if (!record(i, r)) return false;
    out.code = r.code;
    out.pref = std::move(r.pref);
    out.name = std::move(r.name);
    out.number = std::move(r.number);
    out.kind = r.kind <= 2 ? static_cast<NumberKind>(r.kind) : NumberKind::None;
    return true;
}

bool MuniData::locate(double lat_deg, double lon_deg, Municipality& out, double snap_m) {
    if (!src_ || !(std::fabs(lat_deg) <= 90) || !(std::fabs(lon_deg) <= 180)) return false;
    const int32_t lat = to_micro(lat_deg), lon = to_micro(lon_deg);
    std::vector<uint32_t> rings;
    std::vector<uint32_t> inside;  // municipalities with odd parity so far
    Ring r;

    cell_rings(lat, lon, 0, rings);
    for (uint32_t ri : rings) {
        if (!ring(ri, r) || !r.contains(lat, lon)) continue;
        bool odd = false;
        const bool ok = each_edge(r, [&](int32_t yj, int32_t xj, int32_t yi, int32_t xi) {
            if (crosses(lat, lon, yj, xj, yi, xi)) odd = !odd;
        });
        if (!ok || !odd) continue;
        const auto it = std::find(inside.begin(), inside.end(), r.owner);
        if (it == inside.end())
            inside.push_back(r.owner);
        else
            inside.erase(it);
    }
    if (!inside.empty()) {
        out.exact = true;
        return load(*std::min_element(inside.begin(), inside.end()), out);
    }

    // The snap distance is far smaller than a cell, so neighbouring cells suffice.
    const double k = std::cos(lat_deg * kPi / 180.0);
    const double pad_lat = snap_m * 10, pad_lon = pad_lat / std::max(k, 0.01);  // 1 m < 10 micro-degrees
    double best = snap_m;
    uint32_t best_muni = 0;
    bool found = false;
    cell_rings(lat, lon, 1, rings);
    for (uint32_t ri : rings) {
        if (!ring(ri, r) || !r.contains(lat, lon, pad_lat, pad_lon)) continue;
        each_edge(r, [&](int32_t alat, int32_t alon, int32_t blat, int32_t blon) {
            const double d = nearest(lat, lon, k, alat, alon, blat, blon).distance;
            if (d < best) {
                best = d;
                best_muni = r.owner;
                found = true;
            }
        });
    }
    out.exact = false;
    return found && load(best_muni, out);
}

}  // namespace imdk
