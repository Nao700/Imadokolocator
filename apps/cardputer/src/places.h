// The data files on the SD card, and what they say about a position.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "imdk/cached_source.h"
#include "imdk/muni.h"
#include "imdk/nmea.h"
#include "imdk/parks.h"
#include "imdk/spots.h"

struct Query {
    int radius_km = 20;
    bool pota = true, sota = true;
    bool operator==(const Query& o) const { return radius_km == o.radius_km && pota == o.pota && sota == o.sota; }
};

struct Place {
    bool known = false;  // there has been a position
    imdk::Fix fix;
    bool has_municipality = false;
    imdk::Municipality municipality;
    std::vector<imdk::Spot> pota, sota;  // the position is probably at these
    std::vector<imdk::Spot> around;      // nearest first
};

class Places {
public:
    // Opens the files in this folder. False when the card cannot be used at all.
    bool open(const std::string& folder);
    bool has_muni() const { return muni_.is_open(); }
    bool has_parks() const { return parks_.is_open(); }
    uint32_t sota_count() const { return sota_.count(); }
    // The whole list of parks; without it, only the parks with a known area are found.
    bool has_pota_list() const { return pota_.is_open(); }

    Place look_up(const imdk::Fix& fix, const Query& q);

private:
    struct File {
        imdk::FileSource file;
        std::unique_ptr<imdk::CachedSource> cache;
        bool open(const std::string& path, size_t blocks);
    };
    File muni_file_, parks_file_, sota_file_, pota_file_;
    imdk::MuniData muni_;
    imdk::ParkData parks_;
    imdk::SpotData sota_, pota_;
};
