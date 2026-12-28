#include "places.h"

#include <algorithm>

namespace {
constexpr size_t kMaxRows = 50;  // of each kind
}

bool Places::File::open(const std::string& path, size_t blocks) {
    if (!file.open(path.c_str())) return false;
    cache.reset(new imdk::CachedSource(file, blocks));
    return true;
}

bool Places::open(const std::string& folder) {
    const std::string dir = folder + "/";
    if (muni_file_.open(dir + "muni.bin", 4)) muni_.open(*muni_file_.cache);
    if (parks_file_.open(dir + "parks.bin", 4)) parks_.open(*parks_file_.cache);
    // A list fetched by the Windows version (sota.bin, pota.bin) is newer than the one in the data set.
    for (const char* name : {"sota.bin", "spots.bin"})
        if (!sota_.is_open() && sota_file_.open(dir + name, 2)) sota_.open(*sota_file_.cache);
    if (pota_file_.open(dir + "pota.bin", 2)) pota_.open(*pota_file_.cache);
    return muni_.is_open() || parks_.is_open() || sota_.is_open() || pota_.is_open();
}

Place Places::look_up(const imdk::Fix& fix, const Query& q) {
    Place p;
    p.known = true;
    p.fix = fix;
    p.has_municipality = muni_.locate(fix.lat, fix.lon, p.municipality);
    // A data set made for own use can have the parks in spots.bin.
    imdk::SpotData& parks = pota_.is_open() ? pota_ : sota_;
    p.pota = imdk::parks_here(parks, parks_, fix.lat, fix.lon);
    p.sota = sota_.nearby(fix.lat, fix.lon, imdk::kSotaHereM, 1, imdk::kSotaMask);

    const double radius = q.radius_km * 1000.0;
    if (q.pota) p.around = imdk::around(parks, parks_, fix.lat, fix.lon, radius, kMaxRows, imdk::kPotaMask);
    if (q.sota)
        for (imdk::Spot& s : sota_.nearby(fix.lat, fix.lon, radius, kMaxRows, imdk::kSotaMask))
            p.around.push_back(std::move(s));
    std::stable_sort(p.around.begin(), p.around.end(),
                     [](const imdk::Spot& a, const imdk::Spot& b) { return a.distance_m < b.distance_m; });
    return p;
}
