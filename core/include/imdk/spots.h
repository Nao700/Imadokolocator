// spots.bin: POTA parks and SOTA summits (docs/data-format.md).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "imdk/source.h"

namespace imdk {

enum SpotType : uint8_t { kPota = 1, kSota = 2 };
constexpr unsigned kPotaMask = 1u << kPota, kSotaMask = 1u << kSota;
constexpr int16_t kAltUnknown = -32768;

// How close to the reference point counts as being at the park or summit.
constexpr double kPotaHereM = 500.0, kSotaHereM = 200.0;

struct Spot {
    SpotType type = kPota;
    double lat = 0, lon = 0;
    uint8_t points = 0;             // SOTA only
    int16_t alt_m = kAltUnknown;    // SOTA only
    std::string ref, name, area;    // UTF-8
    double distance_m = 0;          // from the query position
    double bearing_deg = 0;         // true north = 0, clockwise

    // Parks from parks.bin. lat, lon, distance and bearing are then those of the
    // nearest point of the edge, and the distance is 0 inside.
    bool has_area = false, inside = false;
    bool area_changed = false;  // the real area has changed since the data was made
};

class SpotData {
public:
    // The source must outlive this object. False when it is not a supported spots.bin.
    bool open(ByteSource& src);
    bool is_open() const { return src_ != nullptr; }
    uint32_t count() const { return count_; }

    // Spots within radius_m, nearest first, at most max_count.
    std::vector<Spot> nearby(double lat, double lon, double radius_m, size_t max_count,
                             unsigned type_mask = kPotaMask | kSotaMask);

private:
    uint32_t lower_bound(int64_t lat);  // first record with latitude >= lat

    ByteSource* src_ = nullptr;
    uint32_t count_ = 0, off_records_ = 0, off_strings_ = 0;
};

}  // namespace imdk
