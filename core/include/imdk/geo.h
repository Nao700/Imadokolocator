// Distance, bearing and micro-degree helpers.
#pragma once

#include <cstdint>

namespace imdk {

constexpr double kEarthRadiusM = 6371008.8;
constexpr double kPi = 3.14159265358979323846;

int32_t to_micro(double deg);
inline double from_micro(int32_t v) { return v / 1000000.0; }

// Great-circle distance in metres (haversine).
double distance_m(double lat1, double lon1, double lat2, double lon2);
// Initial great-circle bearing from point 1 to point 2, 0-360 (true north = 0).
double bearing_deg(double lat1, double lon1, double lat2, double lon2);
// 0 = N, 1 = NNE ... 15 = NNW.
int compass_index(double deg);
const char* compass_en(double deg);
const char* compass_ja(double deg);  // UTF-8

}  // namespace imdk
