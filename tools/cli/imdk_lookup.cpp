// Command-line lookup with the C++ core. Prints the same text as
// tools/data/lookup.py, which the tests compare line by line.
//
//   imdk_lookup --data DIR LAT LON
//   imdk_lookup --data DIR --batch < positions   (one "LAT LON" per line)

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#endif

#include "imdk/geo.h"
#include "imdk/muni.h"
#include "imdk/parks.h"
#include "imdk/spots.h"

using namespace imdk;

static std::string dist(double m) {
    char b[32];
    std::snprintf(b, sizeof b, m < 1000 ? "%.0f m" : "%.1f km", m < 1000 ? m : m / 1000);
    return b;
}

static std::string place(const Spot& s) {
    if (s.inside) return "区域内";
    return (s.has_area ? "区域の端まで " : "") + dist(s.distance_m);
}

static void here(const char* label, const std::vector<Spot>& v) {
    std::printf("%s: %s", label, v.empty() ? "なし" : "");
    for (size_t i = 0; i < v.size(); ++i)
        std::printf("%s%s %s（%s）", i ? " / " : "", v[i].ref.c_str(), v[i].name.c_str(), place(v[i]).c_str());
    std::printf("\n");
}

static void show(MuniData& md, SpotData& sd, ParkData& pd, double lat, double lon) {
    if (md.is_open()) {
        Municipality m;
        if (md.locate(lat, lon, m)) {
            const std::string num = m.number.empty()
                                        ? "JCC/JCG なし"
                                        : (m.kind == NumberKind::Jcg ? "JCG " : "JCC ") + m.number;
            std::printf("市区町村: %s%s  %s%s\n", m.pref.c_str(), m.name.c_str(), num.c_str(),
                        m.exact ? "" : "（境界付近の推定）");
        } else {
            std::printf("市区町村: 該当なし\n");
        }
    }
    if (sd.is_open()) {
        here("POTA", parks_here(sd, pd, lat, lon));
        here("SOTA", sd.nearby(lat, lon, kSotaHereM, 1, kSotaMask));
        std::printf("周辺 20 km 以内:\n");
        for (const Spot& s : around(sd, pd, lat, lon, 20000, 10)) {
            std::string alt;
            if (s.alt_m != kAltUnknown) alt = " " + std::to_string(s.alt_m) + "m";
            char way[32] = "";
            if (!s.inside)
                std::snprintf(way, sizeof way, "%3s %5.1f°  ", compass_en(s.bearing_deg), s.bearing_deg);
            std::printf("  %s %-12s %s%s  %s%s\n", s.type == kPota ? "POTA" : "SOTA", s.ref.c_str(), s.name.c_str(),
                        alt.c_str(), way, place(s).c_str());
        }
    }
}

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::string dir;
    bool batch = false;
    double pos[2];
    int n = 0;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--data") == 0 && i + 1 < argc)
            dir = argv[++i];
        else if (std::strcmp(argv[i], "--batch") == 0)
            batch = true;
        else if (n < 2)
            pos[n++] = std::atof(argv[i]);
    }
    if (dir.empty() || (!batch && n != 2)) {
        std::fprintf(stderr, "usage: imdk_lookup --data DIR (LAT LON | --batch)\n");
        return 2;
    }
    FileSource muni_file, spot_file, park_file;
    MuniData md;
    SpotData sd;
    ParkData pd;
    if (muni_file.open((dir + "/muni.bin").c_str()) && !md.open(muni_file)) std::fprintf(stderr, "bad muni.bin\n");
    if (spot_file.open((dir + "/spots.bin").c_str()) && !sd.open(spot_file)) std::fprintf(stderr, "bad spots.bin\n");
    if (park_file.open((dir + "/parks.bin").c_str()) && !pd.open(park_file)) std::fprintf(stderr, "bad parks.bin\n");
    if (!md.is_open() && !sd.is_open()) {
        std::fprintf(stderr, "no usable data in %s\n", dir.c_str());
        return 1;
    }
    if (!batch) {
        show(md, sd, pd, pos[0], pos[1]);
        return 0;
    }
    char line[128];
    while (std::fgets(line, sizeof line, stdin)) {
        double lat, lon;
        if (std::sscanf(line, "%lf %lf", &lat, &lon) == 2) show(md, sd, pd, lat, lon);
    }
    return 0;
}
