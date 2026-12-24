// Tells WSJT-X where the station is, with the "Location" message of its UDP
// protocol (NetworkMessage.hpp there). See docs/wsjtx-link.md.
#pragma once

#include <string>

namespace imdk {

// The datagram. WSJT-X uses the first 4 characters on the air.
std::string wsjtx_location(const std::string& grid);

// Keeps the grid locator from jumping to and fro when the station is at the
// edge of a square: a new one counts from about 50 m inside.
class SteadyGrid {
public:
    const std::string& update(double lat, double lon);

private:
    std::string grid_;
};

}  // namespace imdk
