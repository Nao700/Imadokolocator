#include "imdk/geo.h"

#include <algorithm>
#include <cmath>

namespace imdk {

static double rad(double deg) { return deg * kPi / 180.0; }

int32_t to_micro(double deg) { return static_cast<int32_t>(std::nearbyint(deg * 1000000.0)); }

double distance_m(double lat1, double lon1, double lat2, double lon2) {
    const double p1 = rad(lat1), p2 = rad(lat2);
    const double sp = std::sin((p2 - p1) / 2), sl = std::sin(rad(lon2 - lon1) / 2);
    const double a = sp * sp + std::cos(p1) * std::cos(p2) * sl * sl;
    return 2 * kEarthRadiusM * std::asin(std::min(1.0, std::sqrt(a)));
}

double bearing_deg(double lat1, double lon1, double lat2, double lon2) {
    const double p1 = rad(lat1), p2 = rad(lat2), dl = rad(lon2 - lon1);
    const double x = std::sin(dl) * std::cos(p2);
    const double y = std::cos(p1) * std::sin(p2) - std::sin(p1) * std::cos(p2) * std::cos(dl);
    return std::fmod(std::atan2(x, y) * 180.0 / kPi + 360.0, 360.0);
}

int compass_index(double deg) { return static_cast<int>(std::floor((deg + 11.25) / 22.5)) & 15; }

const char* compass_en(double deg) {
    static const char* const k[16] = {"N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
                                      "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"};
    return k[compass_index(deg)];
}

const char* compass_ja(double deg) {
    static const char* const k[16] = {"北", "北北東", "北東", "東北東", "東", "東南東", "南東", "南南東",
                                      "南", "南南西", "南西", "西南西", "西", "西北西", "北西", "北北西"};
    return k[compass_index(deg)];
}

}  // namespace imdk
