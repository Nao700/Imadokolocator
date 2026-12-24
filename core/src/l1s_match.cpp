#include <algorithm>
#include <cmath>

#include "imdk/geo.h"
#include "l1s_areas.h"

namespace imdk {

using namespace l1s;

namespace {

// How far away an event is still of interest.
constexpr double kHypocenterKm = 200, kTyphoonKm = 500, kVolcanoKm = 50, kEllipseMarginKm = 20;
constexpr uint32_t kOtherEewRegion = 80;

bool has(const MuniRegions& m, const AlertArea& a) {
    for (int i = m.first; i < m.first + m.count; ++i)
        if (kRegionCodes[i].kind == a.kind && kRegionCodes[i].code == a.code) return true;
    return false;
}

AreaMatch match_region(const AlertArea& a, uint32_t municipality) {
    if (a.kind == AreaKind::Eew && a.code >= kOtherEewRegion) return AreaMatch::Unknown;
    AreaMatch best = AreaMatch::Elsewhere;
    for (size_t i = 0; i < kMuniRegionCount; ++i) {
        const MuniRegions& m = kMuniRegions[i];
        if (m.code / 1000 != municipality / 1000 || !has(m, a)) continue;
        // A warning for the sea is not one for the land beside it.
        if (m.code == municipality) return a.kind == AreaKind::Marine ? AreaMatch::Near : AreaMatch::Here;
        if (a.kind != AreaKind::Marine) best = AreaMatch::Near;
    }
    return best;
}

AreaMatch match_one(const AlertArea& a, uint32_t municipality) {
    const uint32_t prefecture = municipality / 1000;
    switch (a.kind) {
        case AreaKind::Prefecture: return a.code == prefecture ? AreaMatch::Here : AreaMatch::Elsewhere;
        case AreaKind::InPrefecture: return a.code == prefecture ? AreaMatch::Near : AreaMatch::Elsewhere;
        case AreaKind::City:
            if (a.code == municipality || a.code == city_of_ward(municipality)) return AreaMatch::Here;
            return a.code / 1000 == prefecture ? AreaMatch::Near : AreaMatch::Elsewhere;
        default: return match_region(a, municipality);
    }
}

}  // namespace

uint32_t city_of_ward(uint32_t municipality) {
    static const uint32_t cities[] = {1100,  4100,  11100, 12100, 14100, 14130, 14150, 15100, 22100, 22130,
                                      23100, 26100, 27100, 27140, 28100, 33100, 34100, 40100, 40130, 43100};
    // The special wards of Tokyo are municipalities of their own.
    if (municipality % 1000 < 101 || municipality % 1000 > 199 || municipality / 1000 == 13) return municipality;
    uint32_t city = municipality;
    for (uint32_t c : cities)
        if (c <= municipality && c / 1000 == municipality / 1000) city = c;
    return city;
}

double ellipse_share(const L1sReport& r, double lat, double lon) {
    if (r.point != AlertPoint::Ellipse || r.major_km <= 0 || r.minor_km <= 0) return INFINITY;
    const double km = distance_m(r.lat, r.lon, lat, lon) / 1000;
    const double angle = (bearing_deg(r.lat, r.lon, lat, lon) - r.azimuth_deg) * kPi / 180;
    return std::hypot(km * std::cos(angle) / r.major_km, km * std::sin(angle) / r.minor_km);
}

AreaMatch match_area(const L1sReport& r, uint32_t municipality, double lat, double lon) {
    AreaMatch best = AreaMatch::Unknown;
    if (municipality)
        for (const AlertArea& a : r.areas) best = std::max(best, match_one(a, municipality));

    double reach = 0;
    switch (r.point) {
        case AlertPoint::None: break;
        case AlertPoint::Hypocenter: reach = kHypocenterKm; break;
        case AlertPoint::Typhoon: reach = kTyphoonKm; break;
        case AlertPoint::Volcano: reach = kVolcanoKm; break;
        case AlertPoint::Ellipse: {
            const double share = ellipse_share(r, lat, lon);
            if (share <= 1) return AreaMatch::Here;
            // Towards the edge in a straight line; good enough for a margin.
            reach = distance_m(r.lat, r.lon, lat, lon) / 1000 / share + kEllipseMarginKm;
            break;
        }
    }
    if (reach > 0)
        best = std::max(best, distance_m(r.lat, r.lon, lat, lon) <= reach * 1000 ? AreaMatch::Near : AreaMatch::Elsewhere);
    // The bulletin for the northwest Pacific is about the coasts of other countries.
    if (r.kind == 4306) best = AreaMatch::Elsewhere;
    return best;
}

}  // namespace imdk
