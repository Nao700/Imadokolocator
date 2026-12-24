// l1s_map.bin: outlines for drawing the areas of L1S disaster messages.
#pragma once

#include <cstdint>
#include <vector>

#include "imdk/l1s.h"
#include "imdk/source.h"

namespace imdk {

struct GeoPoint {
    float lat, lon;
};

struct MapRing {
    float min_lat, min_lon, max_lat, max_lon;
    std::vector<GeoPoint> points;  // a closed ring does not repeat the first
};

struct MapShape {
    bool closed = true;  // polygons, the holes among the rings; otherwise lines
    std::vector<MapRing> rings;
};

class L1sMap {
public:
    // The source must stay available while this is in use.
    bool open(ByteSource& src);
    bool is_open() const { return src_ != nullptr; }

    // The land of the countries around Japan.
    bool land(MapShape& out) const { return shape(0, 0, out); }
    // False when the map has no such area.
    bool area(const AlertArea& a, MapShape& out) const;

private:
    bool shape(uint8_t kind, uint32_t code, MapShape& out) const;

    ByteSource* src_ = nullptr;
    uint32_t shapes_ = 0, rings_ = 0, off_shapes_ = 0, off_rings_ = 0, off_coords_ = 0;
};

}  // namespace imdk
