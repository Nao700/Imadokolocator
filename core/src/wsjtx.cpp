#include "imdk/wsjtx.h"

#include <cstdint>

#include "imdk/operating_place.h"

namespace imdk {

namespace {

constexpr uint32_t kMagic = 0xadbccbda;
constexpr uint32_t kSchema = 2;  // WSJT-X raises its own to the one it gets, which the logger may not know
constexpr uint32_t kLocation = 11;
constexpr double kMarginDeg = 0.0005;

void add(std::string& s, uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) s += static_cast<char>(v >> shift & 0xff);
}

void add(std::string& s, const std::string& text) {
    add(s, static_cast<uint32_t>(text.size()));
    s += text;
}

}  // namespace

std::string wsjtx_location(const std::string& grid) {
    std::string s;
    add(s, kMagic);
    add(s, kSchema);
    add(s, kLocation);
    add(s, std::string("WSJT-X"));  // the receiver's name
    add(s, grid);
    return s;
}

const std::string& SteadyGrid::update(double lat, double lon) {
    if (!grid_.empty())
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x)
                if (grid_square(lat + y * kMarginDeg, lon + x * kMarginDeg) == grid_) return grid_;
    return grid_ = grid_square(lat, lon);
}

}  // namespace imdk
