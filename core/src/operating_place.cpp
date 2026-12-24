#include "imdk/operating_place.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace imdk {

namespace {

void add(std::string& s, const char* name, const std::string& value) {
    if (!value.empty()) s += std::string("<") + name + ":" + std::to_string(value.size()) + ">" + value + " ";
}

const char* state_name(PlaceState s) {
    switch (s) {
        case PlaceState::Live: return "LIVE";
        case PlaceState::Last: return "LAST";
        case PlaceState::Wait: return "WAIT";
        case PlaceState::Test: return "TEST";
        case PlaceState::Off: break;
    }
    return "OFF";
}

void join(std::string& list, const std::string& item, const char* separator) {
    if (!list.empty()) list += separator;
    list += item;
}

}  // namespace

std::string grid_square(double lat, double lon) {
    if (!(lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180)) return {};
    // In units of the smallest square, 5' by 2.5'. The pole and the date line belong to the last one.
    const int x = std::min(static_cast<int>(std::floor((lon + 180) * 12)), 360 * 12 - 1);
    const int y = std::min(static_cast<int>(std::floor((lat + 90) * 24)), 180 * 24 - 1);
    std::string s;
    s += static_cast<char>('A' + x / 240);
    s += static_cast<char>('A' + y / 240);
    s += static_cast<char>('0' + x / 24 % 10);
    s += static_cast<char>('0' + y / 24 % 10);
    s += static_cast<char>('a' + x % 24);
    s += static_cast<char>('a' + y % 24);
    return s;
}

std::string place_message(const OperatingPlace& p, const std::string& version, bool with_time) {
    std::string s = "imadoko-locator ";
    add(s, "ADIF_VER", "3.1.7");
    add(s, "PROGRAMID", "IMADOKO");
    add(s, "PROGRAMVERSION", version);
    s += "<EOH>\n";
    add(s, "APP_IMADOKO_PROTOCOL", std::to_string(kPlaceProtocol));
    add(s, "APP_IMADOKO_STATE", state_name(p.state));
    if (p.state != PlaceState::Off && p.state != PlaceState::Wait) {
        const Fix& f = p.fix;
        if (with_time && f.has_time && f.has_date) {
            char b[64];
            std::snprintf(b, sizeof b, "%04d%02d%02dT%02d%02d%02dZ", f.year, f.month, f.day, f.hour, f.minute, f.second);
            add(s, "APP_IMADOKO_TIME", b);
        }
        std::string check;  // what the operator should look at before using it
        add(s, "MY_GRIDSQUARE", grid_square(f.lat, f.lon));
        if (p.has_municipality) {
            const Municipality& m = p.municipality;
            add(s, "MY_DXCC", "339");
            add(s, "MY_COUNTRY", "Japan");
            if (m.number.size() >= 4) {
                add(s, "MY_STATE", m.number.substr(0, 2));  // the prefecture in the numbers of JARL and ADIF
                add(s, "MY_CNTY", m.number);
                add(s, "APP_IMADOKO_CNTY_KIND", m.kind == NumberKind::Jcg ? "JCG" : "JCC");
            }
            add(s, "MY_CITY_INTL", m.pref + m.name);
            if (!m.exact) join(check, "CNTY", ",");
        }
        std::string refs, names;
        bool sure = true;
        for (const Spot& spot : p.pota) {
            join(refs, spot.ref, ",");
            join(names, spot.name, "、");
            sure = sure && spot.inside && !spot.area_changed;
        }
        add(s, "MY_POTA_REF", refs);
        add(s, "APP_IMADOKO_POTA_NAME", names);
        if (!sure) join(check, "POTA", ",");
        if (!p.sota.empty()) {
            add(s, "MY_SOTA_REF", p.sota[0].ref);
            add(s, "APP_IMADOKO_SOTA_NAME", p.sota[0].name);
            join(check, "SOTA", ",");  // only the horizontal distance is known
        }
        add(s, "APP_IMADOKO_CHECK", check);
    }
    return s + "<EOR>\n";
}

}  // namespace imdk
