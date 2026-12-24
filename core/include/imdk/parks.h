// parks.bin: the areas of natural parks among the POTA parks, and the searches
// that combine them with the points in spots.bin.
#pragma once

#include <string>
#include <vector>

#include "imdk/polygons.h"
#include "imdk/spots.h"

namespace imdk {

// Positions this close outside the edge of a park still count as being there:
// the edges are simplified and the position has an error of its own.
constexpr double kParkEdgeM = 100.0;

class ParkData : public PolygonFile {
public:
    // The source must outlive this object. False when it is not a supported parks.bin.
    bool open(ByteSource& src);

    // Parks whose area is within radius_m, in file order.
    std::vector<Spot> nearby(double lat, double lon, double radius_m);

    bool has(const std::string& ref) const;
    // True when the area is known and has not changed, so that it alone decides.
    bool settled(const std::string& ref) const;

private:
    struct Ref {
        std::string ref;
        bool changed;
    };
    const Ref* find(const std::string& ref) const;
    std::vector<Ref> refs_;  // sorted
};

// Parks the position is probably at, nearest first: by area where it is known,
// else by the reference point. Parks whose area has changed count by either.
std::vector<Spot> parks_here(SpotData& spots, ParkData& parks, double lat, double lon);

// spots.nearby(), with the known areas of parks in place of their points.
std::vector<Spot> around(SpotData& spots, ParkData& parks, double lat, double lon, double radius_m, size_t max_count,
                         unsigned type_mask = kPotaMask | kSotaMask);

}  // namespace imdk
