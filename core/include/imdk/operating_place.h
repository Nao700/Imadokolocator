// The current place as the logging station's fields of an ADIF record, for
// logging software. The message is described in docs/jlog-link.md.
#pragma once

#include <string>
#include <vector>

#include "imdk/muni.h"
#include "imdk/nmea.h"
#include "imdk/spots.h"

namespace imdk {

constexpr int kPlaceProtocol = 1;

enum class PlaceState {
    Live,  // the receiver has a position now
    Last,  // it had one, and this is the last
    Wait,  // no position yet
    Test,  // from a recording: not where the operator is
    Off,   // the operator stopped sending
};

struct OperatingPlace {
    PlaceState state = PlaceState::Off;
    // The rest is ignored for Wait and Off.
    Fix fix;
    bool has_municipality = false;
    Municipality municipality;
    std::vector<Spot> pota;  // the parks the position is in
    std::vector<Spot> sota;  // the summits it is at; the nearest is used
};

// Maidenhead locator with 6 characters, such as "PM63nr". Empty outside the globe.
std::string grid_square(double lat, double lon);

// One ADI file in UTF-8 with a single record. The time of the position is left
// out unless with_time, which makes messages for the same place equal.
std::string place_message(const OperatingPlace& p, const std::string& version, bool with_time = true);

}  // namespace imdk
