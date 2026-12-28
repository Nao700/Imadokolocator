// Unit tests for the parts of the core that lookup.py has no counterpart for.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "alert_log.h"
#include "imdk/cached_source.h"
#include "imdk/geo.h"
#include "imdk/l1s_map.h"
#include "imdk/lan_link.h"
#include "imdk/muni.h"
#include "imdk/nmea.h"
#include "imdk/operating_place.h"
#include "imdk/parks.h"
#include "imdk/sha256.h"
#include "imdk/spots.h"
#include "imdk/casic.h"
#include "imdk/ubx.h"
#include "imdk/wsjtx.h"
#include "l1s_areas.h"

using namespace imdk;
using Event = NmeaParser::Event;

static int failures = 0;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #x); \
            ++failures; \
        } \
    } while (0)

static bool near(double a, double b, double eps = 1e-9) { return std::fabs(a - b) <= eps; }

// Adds the checksum and line end, and returns the last event.
static Event send(NmeaParser& p, const std::string& body) {
    unsigned sum = 0;
    for (char c : body) sum ^= static_cast<unsigned char>(c);
    char tail[8];
    std::snprintf(tail, sizeof tail, "*%02X\r\n", sum);
    Event last = Event::None;
    for (char c : "$" + body + tail) {
        const Event e = p.feed(c);
        if (e != Event::None) last = e;
    }
    return last;
}

static void test_nmea() {
    NmeaParser p;
    CHECK(send(p, "GPGGA,020025.00,3540.8720,N,13946.0260,E,1,09,0.9,40.5,M,36.7,M,,") == Event::Fix);
    CHECK(p.fix().valid && near(p.fix().lat, 35.6812, 1e-7) && near(p.fix().lon, 139.7671, 1e-7));
    CHECK(p.fix().satellites == 9 && near(p.fix().hdop, 0.9) && p.fix().has_alt && near(p.fix().alt_m, 40.5));
    CHECK(p.fix().has_time && !p.fix().has_date && p.fix().hour == 2 && p.fix().second == 25);

    CHECK(send(p, "GNRMC,020026.00,A,3540.8720,S,13946.0260,W,0.1,,221226,,,A") == Event::Fix);
    CHECK(p.fix().valid && p.fix().lat < 0 && p.fix().lon < 0);
    CHECK(p.fix().has_date && p.fix().year == 2026 && p.fix().month == 12 && p.fix().day == 22);

    // Losing the fix.
    CHECK(send(p, "GNRMC,020027.00,V,,,,,,,221226,,,N") == Event::Fix && !p.fix().valid);
    CHECK(send(p, "GPGGA,020027.00,,,,,0,00,99.9,,M,,M,,") == Event::Fix && !p.fix().valid && !p.fix().has_alt);

    CHECK(send(p, "GNGNS,020028.00,3540.8720,N,13946.0260,E,NNA,12,0.8,41.0,36.7,,") == Event::Fix && p.fix().valid);
    CHECK(send(p, "GNGNS,020028.00,,,,,NNN,00,,,,,") == Event::Fix && !p.fix().valid);

    CHECK(send(p, "GPGSV,1,1,01,01,40,083,46") == Event::Sentence);
    CHECK(send(p, "PMTK010,001") == Event::Sentence);
}

static void test_nmea_rejects() {
    NmeaParser p;
    Event last = Event::None;
    for (char c : std::string("$GPGGA,020025.00,3540.8720,N,13946.0260,E,1,09,0.9,40.5,M,36.7,M,,*00\r\n"))
        if (p.feed(c) != Event::None) last = Event::Fix;
    CHECK(last == Event::None && !p.fix().valid);  // wrong checksum

    // Out-of-range or malformed positions never become a valid fix.
    for (const char* pos : {"9940.0,N,13946.0,E", "3560.0,N,13946.0,E", "3540.0,X,13946.0,E", "35x0.0,N,13946.0,E",
                            "-3540.0,N,13946.0,E", "3540.0,N,18100.0,E", ",,,"}) {
        send(p, std::string("GPRMC,020025,A,") + pos + ",,,221226,,");
        CHECK(!p.fix().valid);
    }
    // Truncated sentences, noise and overlong lines must be survived.
    CHECK(send(p, "GPGGA,") != Event::None && !p.fix().valid);
    CHECK(send(p, "GPRMC") != Event::Fix || !p.fix().valid);
    for (int i = 0; i < 100000; ++i) p.feed(static_cast<char>((i * 7919) >> 3));
    send(p, "GPGGA," + std::string(500, '1'));
    CHECK(send(p, "GPGGA,020025.00,3540.8720,N,13946.0260,E,1,09,0.9,40.5,M,36.7,M,,") == Event::Fix && p.fix().valid);
}

static void test_geo() {
    CHECK(near(distance_m(35, 139, 36, 139) / 1000, 111.2, 0.1));
    CHECK(near(bearing_deg(35, 139, 36, 139), 0));
    CHECK(near(bearing_deg(35, 139, 34, 139), 180));
    CHECK(std::strcmp(compass_ja(350), "北") == 0 && std::strcmp(compass_ja(225), "南西") == 0);
    CHECK(std::strcmp(compass_en(359.99), "N") == 0);
}

static void test_bad_data() {
    std::vector<uint8_t> b(64, 0xFF);
    MemorySource junk(b.data(), static_cast<uint32_t>(b.size())), none(nullptr, 0);
    MuniData m;
    SpotData s;
    ParkData p;
    Municipality out;
    CHECK(!m.open(junk) && !m.open(none) && !m.locate(35, 139, out));
    CHECK(!s.open(junk) && !s.open(none) && s.nearby(35, 139, 1000, 10).empty());
    CHECK(!p.open(junk) && !p.open(none) && p.nearby(35, 139, 1000).empty() && around(s, p, 35, 139, 1000, 9).empty());
    std::memcpy(b.data(), "IMDKMUNI\1\0", 10);
    CHECK(!m.open(junk));  // tables outside the file
    std::memcpy(b.data(), "IMDKSPOT\1\0", 10);
    CHECK(!s.open(junk));
}

// A drill of the Earthquake Early Warning, from the azarashi documentation.
static const char kDrill[] = "QZQSM,55,9AAF89A820000324000050400548C5E2C000000003DFF8001C0000123FB3EB0";

static void test_l1s() {
    NmeaParser p;
    CHECK(send(p, kDrill) == Event::L1s && p.l1s().crc_ok() && p.l1s().prn == 183);
    CHECK(send(p, "QZQSM,55,53AD") == Event::Sentence && send(p, "QZQSM") != Event::L1s);
    const L1sFrame frame = p.l1s();
    const UtcTime now = {2026, 12, 22, 12, 0};
    L1sDecoder d;
    L1sReport r;
    CHECK(d.decode(frame, now, r) && r.test && r.level == AlertLevel::Info && r.title == "緊急地震速報");
    const std::string key = r.key;

    // The same message from another satellite, with another preamble, is no news.
    L1sFrame again = frame;
    again.prn = 184;
    CHECK(d.decode(again, now, r) && r.key == key);

    L1sFrame damaged = frame;
    damaged.bits[10] ^= 4;
    CHECK(!d.decode(damaged, now, r) && !d.decode(L1sFrame(), now, r));

    // The same message as u-blox sends it, in the middle of NMEA.
    std::string payload("\5\1\1\0\x9\0\2\0", 8);
    for (int w = 0; w < 9; ++w)
        for (int i = 3; i >= 0; --i) payload += static_cast<char>(w < 8 ? frame.bits[w * 4 + i] : 0);
    UbxParser u;
    int found = 0;
    const auto feed = [&](const std::string& bytes) {
        for (char c : bytes) {
            p.feed(c);
            L1sFrame f;
            if (u.feed(static_cast<uint8_t>(c)) && u.type() == kUbxRxmSfrbx && l1s_from_sfrbx(u.payload(), u.size(), f)) {
                ++found;
                CHECK(f.prn == 183 && std::memcmp(f.bits, frame.bits, sizeof f.bits) == 0);
            }
        }
    };
    const std::string message = ubx_message(kUbxRxmSfrbx, payload);
    feed("$GPGGA,,,*00\r\n" + message + "$GPGGA");
    CHECK(found == 1);
    feed(message.substr(0, 20) + message);  // the first one was cut off
    feed(message + message);
    CHECK(found >= 2);
    std::string wrong = message;
    wrong[30] ^= 1;
    found = 0;
    feed(std::string(700, '\0') + wrong);
    CHECK(found == 0);
    for (unsigned i = 0; i < 300000; ++i) u.feed(static_cast<uint8_t>((i * 7919) >> 3));
}

static std::string le(uint64_t v, int bytes) {
    std::string s;
    for (int i = 0; i < bytes; ++i) s += static_cast<char>(v >> (8 * i) & 0xFF);
    return s;
}

// Plays a u-blox receiver's part.
static std::string answer(UbxL1sSetup& setup, const std::string& settings) {
    UbxParser u;
    std::string sent;
    for (char c : ubx_message(kUbxCfgValget, std::string("\1\0\0\0", 4) + settings))
        if (u.feed(static_cast<uint8_t>(c))) sent += setup.handle(u);
    return sent;
}

static void test_l1s_setup() {
    const std::string set = std::string("\0\1\0\0", 4);
    const std::string signals = le(0x10310024, 4) + le(1, 1) + le(0x10310012, 4) + le(1, 1) + le(0x10310014, 4);
    const std::string port = le(0x10740001, 4) + le(1, 1) + le(0x20910232, 4) + le(0, 1);

    UbxL1sSetup s;
    s.begin(9600, true);
    CHECK(s.questions().size() == (8 + 4 + 12) + (8 + 4 + 12) + (8 + 4 + 8));
    CHECK(answer(s, signals + le(0, 1)) == ubx_message(kUbxCfgValset, set + le(0x10310014, 4) + le(1, 1)));
    CHECK(s.enabled() && s.take_new_baud() == 0);
    // SFRBX goes on and a 9600 bps link is made faster; what is already right stays out.
    CHECK(answer(s, port + le(0x40520001, 4) + le(9600, 4)) ==
          ubx_message(kUbxCfgValset, set + le(0x20910232, 4) + le(1, 1) + le(0x40520001, 4) + le(38400, 4)));
    CHECK(s.take_new_baud() == 38400 && s.take_new_baud() == 0);
    CHECK(answer(s, port + le(0x40520001, 4) + le(9600, 4)).empty());  // answered twice
    CHECK(s.restore() == ubx_message(kUbxCfgValset, set + le(0x10310014, 4) + le(0, 1)) +
                             ubx_message(kUbxCfgValset, set + le(0x20910232, 4) + le(0, 1) + le(0x40520001, 4) + le(9600, 4)));

    // Already set up by another program: nothing to change or to put back.
    s.begin(115200, true);
    CHECK(answer(s, signals + le(1, 1)).empty() && s.enabled());
    CHECK(answer(s, le(0x10740001, 4) + le(1, 1) + le(0x20910232, 4) + le(1, 1)).empty() && s.restore().empty());

    // The speed was chosen by hand: unused sentences make room instead.
    s.begin(9600, false);
    CHECK(answer(s, port + le(0x209100CA, 4) + le(1, 1) + le(0x209100C0, 4) + le(1, 1) + le(0x209100C5, 4) + le(1, 1) +
                        le(0x209100B1, 4) + le(0, 1)).size() == 8 + 4 + 4 * 5);
    CHECK(s.take_new_baud() == 0 && !s.enabled());
    CHECK(answer(s, "\xFF\xFF\xFF\xFF\xFF").empty() && answer(s, le(0x10310014, 4)).empty());
}

static L1sReport report(std::vector<AlertArea> areas) {
    L1sReport r;
    r.areas = std::move(areas);
    return r;
}

static L1sReport report(AlertPoint point, double lat, double lon) {
    L1sReport r;
    r.point = point;
    r.lat = lat;
    r.lon = lon;
    return r;
}

static void test_l1s_areas() {
    using M = AreaMatch;
    const auto at = [](const L1sReport& r, uint32_t code) { return match_area(r, code, 35.68, 139.76); };
    const uint32_t chiyoda = 13101, kumakogen = 38386, matsuyama = 38201, ainan = 38506, kochi = 39201;

    CHECK(at(report({{AreaKind::Prefecture, 38}}), kumakogen) == M::Here);
    CHECK(at(report({{AreaKind::Prefecture, 38}}), kochi) == M::Elsewhere);
    CHECK(at(report({{AreaKind::Prefecture, 13}, {AreaKind::InPrefecture, 38}}), kumakogen) == M::Near);

    // Wards count as their city, those of Tokyo do not.
    CHECK(city_of_ward(1105) == 1100 && city_of_ward(14133) == 14130 && city_of_ward(22138) == 22130);
    CHECK(city_of_ward(27141) == 27140 && city_of_ward(13101) == 13101 && city_of_ward(38386) == 38386);
    CHECK(at(report({{AreaKind::City, 1100}}), 1105) == M::Here && at(report({{AreaKind::City, 1105}}), 1105) == M::Here);
    CHECK(at(report({{AreaKind::City, 1202}}), 1105) == M::Near && at(report({{AreaKind::City, 13100}}), 13101) == M::Near);

    // Earthquake early warning: Ehime, and Shikoku as a whole.
    CHECK(at(report({{AreaKind::Eew, 43}}), matsuyama) == M::Here && at(report({{AreaKind::Eew, 67}}), matsuyama) == M::Here);
    CHECK(at(report({{AreaKind::Eew, 43}}), chiyoda) == M::Elsewhere && at(report({{AreaKind::Eew, 80}}), chiyoda) == M::Unknown);
    // Tsunami: 600 is the Uwa Sea coast of Ehime.
    CHECK(at(report({{AreaKind::Tsunami, 600}}), ainan) == M::Here);
    CHECK(at(report({{AreaKind::Tsunami, 600}}), kumakogen) == M::Near && at(report({{AreaKind::Tsunami, 600}}), kochi) == M::Elsewhere);
    CHECK(at(report({{AreaKind::Weather, 130000}}), chiyoda) == M::Here && at(report({{AreaKind::Weather, 130000}}), kochi) == M::Elsewhere);
    // A warning for the sea is at most near.
    CHECK(at(report({{AreaKind::Marine, 4020}}), kochi) == M::Near && at(report({{AreaKind::Marine, 4020}}), chiyoda) == M::Elsewhere);

    // Nothing to compare.
    CHECK(at(report({}), chiyoda) == M::Unknown && at(report({{AreaKind::Eew, 43}}), 0) == M::Unknown);

    CHECK(match_area(report(AlertPoint::Hypocenter, 36, 140), chiyoda, 35.68, 139.76) == M::Near);
    CHECK(match_area(report(AlertPoint::Hypocenter, 33, 132), chiyoda, 35.68, 139.76) == M::Elsewhere);
    CHECK(match_area(report(AlertPoint::Typhoon, 32, 139), 0, 35.68, 139.76) == M::Near);

    // 100 km long to the northeast and southwest, 20 km wide.
    L1sReport e = report(AlertPoint::Ellipse, 35, 139);
    e.major_km = 50;
    e.minor_km = 10;
    e.azimuth_deg = 45;
    CHECK(match_area(e, chiyoda, 35.25, 139.3) == M::Here && match_area(e, chiyoda, 34.75, 138.7) == M::Here);
    CHECK(match_area(e, chiyoda, 34.75, 139.3) == M::Elsewhere && match_area(e, chiyoda, 35, 139) == M::Here);
    CHECK(match_area(e, chiyoda, 35.38, 139.46) == M::Near);

    // What the drill in kDrill is about.
    NmeaParser p;
    send(p, kDrill);
    L1sDecoder d;
    L1sReport r;
    CHECK(d.decode(p.l1s(), {2026, 12, 22, 2, 0}, r) && !r.areas.empty() && r.areas[0].kind == AreaKind::Eew);
}

static void test_l1s_map(const char* path) {
    FileSource file;
    L1sMap map;
    MapShape s;
    CHECK(!map.area({AreaKind::Prefecture, 1}, s));
    CHECK(file.open(path) && map.open(file));
    CHECK(map.land(s) && s.closed && s.rings.size() > 10);
    for (uint32_t i = 0; i < l1s::kMuniRegionCount; ++i) {
        const l1s::MuniRegions& m = l1s::kMuniRegions[i];
        for (int k = m.first; k < m.first + m.count; ++k) {
            const AlertArea a = {l1s::kRegionCodes[k].kind, l1s::kRegionCodes[k].code};
            if (!map.area(a, s)) std::printf("no shape for %d %u\n", static_cast<int>(a.kind), a.code), ++failures;
        }
        if (i && l1s::kMuniRegions[i - 1].code >= m.code) std::printf("out of order: %u\n", m.code), ++failures;
    }
    CHECK(map.area({AreaKind::Tsunami, 610}, s) && !s.closed);
    CHECK(map.area({AreaKind::InPrefecture, 13}, s) && s.closed);
    for (const MapRing& r : s.rings)
        for (const GeoPoint& q : r.points)
            CHECK(q.lat >= r.min_lat && q.lat <= r.max_lat && q.lon >= r.min_lon && q.lon <= r.max_lon);
    // A ward, and "the other municipalities" of a prefecture.
    MapShape city, ward;
    CHECK(map.area({AreaKind::City, 1100}, city) && map.area({AreaKind::City, 1105}, ward));
    CHECK(city.rings.size() == ward.rings.size() && map.area({AreaKind::City, 1999}, ward) && ward.rings.size() > 1);
    CHECK(!map.area({AreaKind::Weather, 7}, s));

    // Damaged files must not crash.
    std::vector<uint8_t> bytes(file.size());
    CHECK(file.read(0, bytes.data(), bytes.size()));
    MemorySource cut(bytes.data(), 40000);
    CHECK(!map.open(cut));
    unsigned seed = 1;
    for (int i = 0; i < 300; ++i) {
        std::vector<uint8_t> bad(bytes.begin(), bytes.begin() + 400000);
        for (int k = 0; k < 40; ++k) {
            seed = seed * 1103515245u + 12345u;
            bad[(seed >> 8) % (i % 2 ? 2000 : bad.size())] ^= static_cast<uint8_t>(seed >> 3 | 1);
        }
        MemorySource src(bad.data(), static_cast<uint32_t>(bad.size()));
        if (map.open(src))
            for (uint32_t c = 0; c < 60; ++c) map.area({static_cast<AreaKind>(c % 8), c}, s);
    }
}

static void test_wsjtx() {
    const char expected[] = "\xad\xbc\xcb\xda\0\0\0\x02\0\0\0\x0b\0\0\0\x06WSJT-X\0\0\0\x06PM63ns";
    CHECK(wsjtx_location("PM63ns") == std::string(expected, sizeof expected - 1));

    // PM95vq begins at 139.75 E, 35 40' N.
    SteadyGrid g;
    CHECK(g.update(35.68, 139.7499) == "PM95uq" && g.update(35.68, 139.7504) == "PM95uq");
    CHECK(g.update(35.68, 139.7506) == "PM95vq" && g.update(35.68, 139.7496) == "PM95vq");
    CHECK(g.update(35.6663, 139.7496) == "PM95vq" && g.update(35.68, 139.7494) == "PM95uq");
    CHECK(g.update(-34.9, -56.2) == "GF15vc" && g.update(91, 0).empty() && g.update(35.68, 139.7501) == "PM95vq");
}

static void test_operating_place() {
    CHECK(grid_square(35.6812, 139.7671) == "PM95vq" && grid_square(33.7565, 133.1388) == "PM63ns");
    CHECK(grid_square(41.7147, -72.7272) == "FN31pr" && grid_square(-34.9, -56.2) == "GF15vc");
    CHECK(grid_square(90, 180) == "RR99xx" && grid_square(-90, -180) == "AA00aa" && grid_square(91, 0).empty());

    const std::string head = "imadoko-locator <ADIF_VER:5>3.1.7 <PROGRAMID:7>IMADOKO <PROGRAMVERSION:5>1.2.3 <EOH>\n"
                             "<APP_IMADOKO_PROTOCOL:1>1 ";
    OperatingPlace p;
    CHECK(place_message(p, "1.2.3") == head + "<APP_IMADOKO_STATE:3>OFF <EOR>\n");

    NmeaParser n;
    send(n, "GPGGA,020025.00,3345.3900,N,13308.3280,E,1,09,0.9,1328,M,36.7,M,,");
    send(n, "GNRMC,020025.00,A,3345.3900,N,13308.3280,E,0.1,,221226,,,A");
    p.state = PlaceState::Live;
    p.fix = n.fix();
    p.has_municipality = true;
    p.municipality = {38386, "愛媛県", "上浮穴郡久万高原町", "38005", NumberKind::Jcg, true};
    Spot park;
    park.ref = "JP-0146";
    park.name = "石鎚国定公園";
    park.has_area = park.inside = true;
    p.pota = {park};
    const std::string place = "<MY_GRIDSQUARE:6>PM63ns <MY_DXCC:3>339 <MY_COUNTRY:5>Japan <MY_STATE:2>38 <MY_CNTY:5>38005 "
                              "<APP_IMADOKO_CNTY_KIND:3>JCG <MY_CITY_INTL:36>愛媛県上浮穴郡久万高原町 "
                              "<MY_POTA_REF:7>JP-0146 <APP_IMADOKO_POTA_NAME:18>石鎚国定公園 ";
    CHECK(place_message(p, "1.2.3") == head + "<APP_IMADOKO_STATE:4>LIVE <APP_IMADOKO_TIME:16>20261222T020025Z " + place + "<EOR>\n");
    CHECK(place_message(p, "1.2.3", false) == head + "<APP_IMADOKO_STATE:4>LIVE " + place + "<EOR>\n");

    // Everything the operator should check.
    p.state = PlaceState::Test;
    p.municipality.exact = false;
    Spot other = park;
    other.ref = "JP-1234";
    other.inside = false;
    p.pota.push_back(other);
    Spot summit;
    summit.type = kSota;
    summit.ref = "JA5/EH-001";
    summit.name = "Ishiduchisan";
    p.sota = {summit};
    const std::string all = place_message(p, "1.2.3");
    CHECK(all.find("<MY_POTA_REF:15>JP-0146,JP-1234 ") != std::string::npos);
    CHECK(all.find("<MY_SOTA_REF:10>JA5/EH-001 <APP_IMADOKO_SOTA_NAME:12>Ishiduchisan <APP_IMADOKO_CHECK:14>CNTY,POTA,SOTA <EOR>") != std::string::npos);

    // At sea, and no number for the municipality.
    p = {};
    p.state = PlaceState::Last;
    p.fix = n.fix();
    CHECK(place_message(p, "1", false).find("LAST <MY_GRIDSQUARE:6>PM63ns <EOR>") != std::string::npos);
}

static std::string hex(const Digest& d) {
    std::string s;
    char b[3];
    for (uint8_t v : d) std::snprintf(b, sizeof b, "%02x", v), s += b;
    return s;
}

static void test_sha256() {
    CHECK(hex(sha256("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(hex(sha256("")) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(hex(sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    CHECK(hex(sha256(std::string(1000000, 'a'))) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    // RFC 4231, cases 2 and 6.
    CHECK(hex(hmac_sha256("Jefe", "what do ya want for nothing?")) ==
          "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
    CHECK(hex(hmac_sha256(std::string(131, '\xaa'), "Test Using Larger Than Block-Size Key - Hash Key First")) ==
          "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
}

static void test_lan_code() {
    unsigned seed = 7;
    const RandomBytes random = [&](uint8_t* p, size_t n) {
        while (n--) seed = seed * 1103515245u + 12345u, *p++ = static_cast<uint8_t>(seed >> 16);
    };
    const std::string code = make_lan_code(random), plain = normalize_lan_code(code);
    CHECK(code.size() == 19 && plain.size() == 16 && code != make_lan_code(random));
    CHECK(normalize_lan_code("0123-4567-89AB-CDE4") == "0123456789ABCDE4");
    CHECK(normalize_lan_code(" oi23 4567 89ab cde4") == "0123456789ABCDE4");
    CHECK(normalize_lan_code("").empty() && normalize_lan_code(code + "0").empty() && normalize_lan_code("U" + code.substr(1)).empty());
    for (int i = 0; i < 15; ++i) {  // a wrong character, and two that were swapped
        std::string bad = plain;
        bad[i] = bad[i] == '5' ? '6' : '5';
        CHECK(normalize_lan_code(bad).empty());
        bad = plain;
        std::swap(bad[i], bad[i + 1]);
        if (i < 14 && bad != plain) CHECK(normalize_lan_code(bad).empty());
    }
}

// The example in docs/lan-link.md, calculated with Python.
static void test_lan_example() {
    LanReceiver r;
    LanReceiver::Message m;
    bool got = false;
    CHECK(r.start("0123-4567-89AB-CDE4", "SHACK-PC", [](uint8_t* p, size_t n) {
        for (int v = 0xff; n--; v -= 0x11) *p++ = static_cast<uint8_t>(v);
    }));
    CHECK(r.receive("IMADOKO-LAN1 ce7cd14f9177acc7a9c9f7f6367d6e40\n"
                    "HELLO 0123456789abcdef 00112233445566778899aabbccddeeff\nMy-Phone", 0, m, got) ==
          "IMADOKO-LAN1 28171d8e6ca4335a28d71ad5112cdddd\n"
          "WELCOME 00112233445566778899aabbccddeeff ffeeddccbbaa99887766554433221100\nSHACK-PC");
    CHECK(r.receive("IMADOKO-LAN1 9bba9ebbe671854a5c911b395bb2a81b\n"
                    "PLACE 00112233445566778899aabbccddeeff ffeeddccbbaa99887766554433221100 1\n<EOH><EOR>\n", 0, m, got) ==
          "IMADOKO-LAN1 de4159a29f6d4a4365068c4add78b869\n"
          "ACK 00112233445566778899aabbccddeeff ffeeddccbbaa99887766554433221100 1\n");
    CHECK(got && m.device == "0123456789abcdef" && m.name == "My-Phone" && m.text == "<EOH><EOR>\n");
}

static void test_lan_link() {
    unsigned seed = 1;
    const RandomBytes random = [&](uint8_t* p, size_t n) {
        while (n--) seed = seed * 1103515245u + 12345u, *p++ = static_cast<uint8_t>(seed >> 16);
    };
    const std::string code = make_lan_code(random), device = make_lan_device(random);
    LanSender s;
    LanReceiver r;
    LanReceiver::Message m;
    LanSender::Datagram d, hello;
    bool got = false;
    CHECK(!s.start("1234", device, "phone", random) && !s.poll(0, d));
    CHECK(s.start(code, device, "スマホ\n", random) && r.start(code, "シャックのPC", random));
    s.set_message("A at 1", "A");

    // Searching, until the receiver answers.
    CHECK(s.poll(1000, d) && d.search && !s.poll(3999, d) && s.poll(4000, hello) && hello.search);
    CHECK(hello.data.find("A at 1") == std::string::npos);  // the place is not told to everyone
    const std::string welcome = r.receive(hello.data, 4000, m, got);
    CHECK(!got && s.receive(welcome) && s.state() == LanSender::State::Connected && !s.delivered());
    CHECK(s.receiver_name() == "シャックのPC");
    CHECK(s.poll(4001, d) && !d.search);
    const std::string first = d.data;
    const std::string ack = r.receive(first, 4001, m, got);
    CHECK(got && m.text == "A at 1" && m.device == device && m.name == "スマホ");
    CHECK(s.receive(ack) && !s.receive(ack) && s.delivered());

    // Repeated after 5 s, at once after a change.
    s.set_message("A at 6", "A");
    CHECK(!s.poll(9000, d) && s.poll(9001, d) && s.receive(r.receive(d.data, 9001, m, got)) && m.text == "A at 6");
    s.set_message("B at 7", "B");
    CHECK(s.poll(9002, d) && s.receive(r.receive(d.data, 9002, m, got)) && m.text == "B at 7");

    // Repetitions by someone else, changes, and another code.
    CHECK(r.receive(first, 9003, m, got).empty() && !got);
    CHECK(r.receive(d.data, 9003, m, got).empty() && !got);
    s.set_message("C", "C");
    CHECK(s.poll(9004, d));
    for (size_t i = 0; i < d.data.size(); ++i) {
        std::string bad = d.data;
        bad[i] ^= 1;
        CHECK(r.receive(bad, 9004, m, got).empty() && !got);
        CHECK(r.receive(d.data.substr(0, i), 9004, m, got).empty() && !got);
    }
    LanReceiver other;
    CHECK(other.start(make_lan_code(random), "x", random) && other.receive(d.data, 9004, m, got).empty() && !got);
    // An old HELLO does not disturb the session in use, however many there are.
    for (int i = 0; i < 40; ++i) {
        LanSender old;
        CHECK(old.start(code, device, "old", random) && old.poll(0, hello) && !r.receive(hello.data, 9005 + i, m, got).empty());
    }
    CHECK(!r.receive(d.data, 9100, m, got).empty() && got && m.text == "C");

    // The receiver was restarted: found again, and what was sent before is worthless.
    CHECK(r.start(code, "PC", random));
    uint64_t now = 9004;
    while (s.state() == LanSender::State::Connected && now < 30000) {
        now += 100;
        if (s.poll(now, d)) CHECK(d.search || r.receive(d.data, now, m, got).empty());
    }
    CHECK(now - 9004 <= 9000 && d.search && !s.receive(welcome) && !s.delivered());
    CHECK(s.receive(r.receive(d.data, now, m, got)) && s.poll(now, d));
    CHECK(r.receive(first, now, m, got).empty() && s.receive(r.receive(d.data, now, m, got)) && m.text == "C");

    // The end. A copy that arrives as well is ignored.
    const std::string off = s.last_datagram("OFF");
    CHECK(!r.receive(off, now, m, got).empty() && m.text == "OFF" && r.receive(off, now, m, got).empty());
    s.stop();
    CHECK(s.last_datagram("OFF").empty() && !s.poll(now + 60000, d) && !s.receive(ack));
}

static void test_cached_source() {
    struct Base : MemorySource {
        using MemorySource::MemorySource;
        int reads = 0;
        bool broken = false;
        bool read(uint32_t off, void* dst, size_t n) override {
            ++reads;
            return !broken && MemorySource::read(off, dst, n);
        }
    };
    std::string data(3 * CachedSource::kBlock + 100, '\0');
    for (size_t i = 0; i < data.size(); ++i) data[i] = static_cast<char>(i * 7 + i / 251);
    Base base(data.data(), static_cast<uint32_t>(data.size()));
    CachedSource c(base, 2);
    CHECK(c.size() == data.size());
    const auto same = [&](uint32_t off, size_t n) {
        std::string got(n, '?');
        return c.read(off, &got[0], n) && got == data.substr(off, n);
    };
    CHECK(same(10, 20) && same(4000, 90) && base.reads == 1);
    CHECK(same(4090, 20) && base.reads == 2);                    // across two blocks
    CHECK(same(0, 5) && same(12300, 88) && base.reads == 3);     // the short block at the end
    CHECK(same(5, 5) && base.reads == 3);                        // the one used last was kept
    CHECK(same(0, data.size()) && same(data.size() - 1, 1));
    char byte;
    const auto size = static_cast<uint32_t>(data.size());
    CHECK(!c.read(size, &byte, 1) && !c.read(size - 1, data.data(), 2) && c.read(size, &byte, 0));
    base.broken = true;
    CHECK(!same(4096, 1));
    base.broken = false;
    CHECK(same(4096, 1));  // a failed read leaves nothing behind
}

// The list of reports of the Cardputer version.
static void test_alert_log() {
    const auto report = [](const char* key, AlertLevel level, uint32_t prefecture) {
        L1sReport r;
        r.key = r.text = key;
        r.level = level;
        r.kind = 1;
        r.areas = {{AreaKind::Prefecture, prefecture}};
        return r;
    };
    constexpr uint32_t start = 0xFFFFFF00u;  // millis() wraps around during the test
    AlertLog log;
    CHECK(!log.top() && !log.take_news(true));
    log.set_place(38206, 33.77, 133.11);
    CHECK(log.add(report("here", AlertLevel::Warning, 38), "", start));
    CHECK(!log.add(report("here", AlertLevel::Warning, 38), "", start + 5));
    CHECK(log.add(report("far", AlertLevel::Emergency, 13), "", start + 10));
    CHECK(log.add(report("info", AlertLevel::Info, 38), "", start + 20));
    CHECK(log.all().size() == 3 && log.all()[0].report.key == "info" && log.top()->report.key == "here");
    const Alert* a = log.take_news(false);
    CHECK(a && a->report.key == "here" && !log.take_news(false));
    log.set_place(13101, 35.68, 139.77);  // moved to where the other one applies
    a = log.take_news(false);
    CHECK(a && a->report.key == "far" && !log.take_news(true));

    log.expire(start + 599999);
    CHECK(log.top() && log.top()->report.key == "far");
    L1sReport off = report("off", AlertLevel::Info, 13);
    off.cancelled = true;
    CHECK(log.add(off, "", start + 1000) && log.all()[1].superseded && log.top()->report.key == "off");
    log.expire(start + 601000);
    CHECK(!log.top() && log.all().size() == 4);
    for (int i = 0; i < 50; ++i) log.add(report(std::to_string(i).c_str(), AlertLevel::Info, 1), "", start);
    CHECK(log.all().size() == 30 && log.all()[0].report.key == "49");
}

static void test_casic_setup() {
    const auto hear = [](CasicL1sSetup& s, const std::string& body, uint32_t now) {
        int sum = 0;
        for (char c : body) sum ^= c;
        char tail[8];
        std::snprintf(tail, sizeof tail, "*%02X\r\n", sum);
        for (char c : "$" + body + tail) s.feed(c, now);
    };
    const std::string ask = "$PCAS06,0*1B\r\n";
    CasicL1sSetup other;  // another receiver: three questions, then silence
    CHECK(other.poll(0) == ask && other.poll(500).empty() && other.poll(1000) == ask && other.poll(2000) == ask);
    CHECK(other.poll(3000).empty() && other.poll(60000).empty() && other.version().empty() && !other.too_old());

    CasicL1sSetup old;
    hear(old, "GPTXT,01,01,02,SW=URANUS6,V6.3.2.0", 0);
    CHECK(old.version() == "V6.3.2.0" && old.too_old() && old.poll(1000).empty());

    CasicL1sSetup s;
    CHECK(s.poll(0) == ask);
    hear(s, "GPTXT,01,01,02,SW=URANUS6,V6.3.8.0", 100);
    CHECK(!s.too_old() && !s.enabled(100) && s.poll(1000) == "$PCAS04,FF*29\r\n");
    const std::string on = s.poll(2000);
    CHECK(on.size() == 14 && on.substr(0, 2) == "\xBA\xCE" && on.back() == 1);
    hear(s, "QZQSM,,", 3000);
    CHECK(s.enabled(3000) && !s.enabled(9000));
    hear(s, "QZQSM,,", 21900);
    CHECK(s.poll(22000).empty());
    CHECK(s.poll(60000) == "$PCAS04,FF*29\r\n");  // it went quiet: once more
    for (char c : std::string("$QZQSM,,*00\r\n")) s.feed(c, 70000);
    CHECK(!s.enabled(70000));
}

int main(int argc, char** argv) {
    test_l1s();
    test_l1s_setup();
    test_casic_setup();
    test_operating_place();
    test_wsjtx();
    test_sha256();
    test_lan_code();
    test_lan_example();
    test_lan_link();
    test_l1s_areas();
    test_l1s_map(argc > 1 ? argv[1] : "data/l1s_map.bin");
    test_nmea();
    test_nmea_rejects();
    test_geo();
    test_bad_data();
    test_cached_source();
    test_alert_log();
    if (!failures) std::printf("all core tests passed\n");
    return failures != 0;
}
