// Reader for the polygon layout shared by muni.bin and parks.bin (docs/data-format.md).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "imdk/geo.h"
#include "imdk/source.h"

namespace imdk {

class PolygonFile {
public:
    bool is_open() const { return src_ != nullptr; }

protected:
    struct Ring {
        uint32_t owner;  // record number
        int32_t min_lat, min_lon, max_lat, max_lon;
        uint32_t coord_off, count;

        bool contains(int32_t lat, int32_t lon, double pad_lat = 0, double pad_lon = 0) const {
            return lat >= min_lat - pad_lat && lat <= max_lat + pad_lat && lon >= min_lon - pad_lon &&
                   lon <= max_lon + pad_lon;
        }
    };
    struct Record {
        uint32_t code;
        std::string pref, name, number;
        uint8_t kind;
    };

    bool open(ByteSource& src, const char* magic);
    bool record(uint32_t i, Record& out);
    bool ring(uint32_t i, Ring& out);
    // Ring numbers of the position's grid cell and of the cells up to `around` steps away.
    void cell_rings(int32_t lat, int32_t lon, int around, std::vector<uint32_t>& out);

    // Calls f(prev_lat, prev_lon, lat, lon) for every edge, decoding as it goes
    // so that no ring has to be held in memory. False when the data is damaged.
    template <class F>
    bool each_edge(const Ring& r, F f) {
        Cursor cur(*src_, off_coords_ + r.coord_off);
        int32_t lat = 0, lon = 0, first_lat = 0, first_lon = 0;
        for (uint32_t i = 0; i < r.count; ++i) {
            int32_t dlat, dlon;
            if (!cur.svarint(dlat) || !cur.svarint(dlon)) return false;
            const int32_t plat = lat, plon = lon;
            // Unsigned sums, so that damaged data wraps instead of being undefined.
            lat = static_cast<int32_t>(static_cast<uint32_t>(lat) + static_cast<uint32_t>(dlat));
            lon = static_cast<int32_t>(static_cast<uint32_t>(lon) + static_cast<uint32_t>(dlon));
            if (i == 0) {
                first_lat = lat;
                first_lon = lon;
            } else {
                f(plat, plon, lat, lon);
            }
        }
        if (r.count) f(lat, lon, first_lat, first_lon);
        return true;
    }

    // True when a line east from the position crosses edge j-i.
    static bool crosses(int32_t lat, int32_t lon, int32_t yj, int32_t xj, int32_t yi, int32_t xi) {
        if ((yi > lat) == (yj > lat)) return false;
        return lon < xi + (static_cast<double>(lat) - yi) * (static_cast<double>(xj) - xi) /
                              (static_cast<double>(yj) - yi);
    }

    // The nearest point of edge a-b in metres east (x) and north (y) of the
    // position, in a local flat projection. k is the cosine of the latitude.
    struct Offset {
        double x, y, distance;
    };
    static constexpr double kMetresPerMicro = kPi * kEarthRadiusM / 180 / 1000000;
    static Offset nearest(int32_t lat, int32_t lon, double k, int32_t alat, int32_t alon, int32_t blat, int32_t blon) {
        const double ax = (static_cast<double>(alon) - lon) * k * kMetresPerMicro,
                     ay = (static_cast<double>(alat) - lat) * kMetresPerMicro,
                     bx = (static_cast<double>(blon) - lon) * k * kMetresPerMicro,
                     by = (static_cast<double>(blat) - lat) * kMetresPerMicro;
        const double dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
        // The parentheses keep the min / max macros of windows.h away.
        const double t = len2 == 0 ? 0.0 : (std::max)(0.0, (std::min)(1.0, -(ax * dx + ay * dy) / len2));
        const double x = ax + t * dx, y = ay + t * dy;
        return {x, y, std::hypot(x, y)};
    }

    ByteSource* src_ = nullptr;
    uint32_t count_ = 0, ring_count_ = 0;

private:
    uint32_t cell_ = 0, rows_ = 0, cols_ = 0;
    int32_t lat0_ = 0, lon0_ = 0;
    uint32_t off_records_ = 0, off_rings_ = 0, off_grid_ = 0, off_list_ = 0, off_coords_ = 0, off_strings_ = 0;
};

}  // namespace imdk
