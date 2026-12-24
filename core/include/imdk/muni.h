// muni.bin: municipality polygons with JCC / JCG numbers (docs/data-format.md).
#pragma once

#include <cstdint>
#include <string>

#include "imdk/polygons.h"

namespace imdk {

enum class NumberKind : uint8_t { None = 0, Jcc = 1, Jcg = 2 };

struct Municipality {
    uint32_t code = 0;
    std::string pref, name, number;  // UTF-8
    NumberKind kind = NumberKind::None;
    bool exact = false;  // false: outside every polygon, snapped to the nearest border
};

class MuniData : public PolygonFile {
public:
    // The source must outlive this object. False when it is not a supported muni.bin.
    bool open(ByteSource& src) { return PolygonFile::open(src, "IMDKMUNI"); }

    // Municipality at a position. Positions outside every polygon take the
    // nearest one within snap_m (coastlines are simplified). False when none.
    bool locate(double lat, double lon, Municipality& out, double snap_m = 300.0);

private:
    bool load(uint32_t i, Municipality& out);
};

}  // namespace imdk
