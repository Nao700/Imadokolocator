// QZSS L1S disaster and crisis messages (災危通報).
//
// Message type 43 carries reports of the Japan Meteorological Agency
// (IS-QZSS-DCR), type 44 J-Alert, L-Alert and local government messages
// (IS-QZSS-DCX). Everything else on L1S is ignored.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace imdk {

// One 250-bit L1S message, as the receiver passed it on.
struct L1sFrame {
    int prn = 0;               // 183 and up, 0: unknown
    uint8_t bits[32] = {};     // most significant bit first; the last 6 bits are 0

    uint64_t field(int first, int count) const;  // count <= 64
    bool crc_ok() const;
};

struct UtcTime {
    int year = 0, month = 0, day = 0, hour = 0, minute = 0;
};

enum class AlertLevel {
    Info,       // also every test, drill, cancellation and all-clear
    Warning,
    Emergency,
};

// The numbers are also those of the shapes in l1s_map.bin.
enum class AreaKind : uint8_t {
    Prefecture = 1,    // all of it; 1 to 47
    InPrefecture = 2,  // somewhere in it
    City = 3,          // local government code without its check digit, as Municipality::code
    Eew = 4,           // the forecast regions of the Japan Meteorological Agency
    Weather = 5,
    Tsunami = 6,
    Marine = 7,
};

struct AlertArea {
    AreaKind kind;
    uint32_t code;
};

enum class AlertPoint : uint8_t { None, Hypocenter, Typhoon, Volcano, Ellipse };

struct L1sReport {
    AlertLevel level = AlertLevel::Info;
    bool test = false;       // a test or a drill
    bool cancelled = false;  // cancelled, or an all-clear
    int kind = 0;            // the same for all reports on one kind of disaster, such as tsunami
    UtcTime time;            // when it was issued; year 0 when the message does not say (type 44)
    std::string title;       // "緊急地震速報"
    std::string text;        // the whole report, lines separated by \n
    // The same for every repetition of a message, and for all pages of a long
    // one. Messages repeat every few seconds for as long as they are in force.
    std::string key;

    // Where it applies. Both can be missing.
    std::vector<AlertArea> areas;
    AlertPoint point = AlertPoint::None;
    double lat = 0, lon = 0;
    // Ellipse only. The azimuth of the long axis is clockwise from north.
    double major_km = 0, minor_km = 0, azimuth_deg = 0;
};

enum class AreaMatch : uint8_t {
    Unknown,    // the report or the position does not say
    Elsewhere,
    Near,       // in the same prefecture, or near the epicentre, typhoon or volcano
    Here,
};

// Whether a report concerns this place. `municipality` is Municipality::code, 0 when unknown.
AreaMatch match_area(const L1sReport& r, uint32_t municipality, double lat, double lon);

// The designated city that a ward belongs to; other codes are returned as they are.
uint32_t city_of_ward(uint32_t municipality);

// Distance and direction of a point from the centre of the ellipse, as a share
// of the distance to its edge: up to 1 is inside.
double ellipse_share(const L1sReport& r, double lat, double lon);

class L1sDecoder {
public:
    // Messages leave out the year, so `now` (UTC) supplies it.
    // False: damaged, empty, or not a report for Japan.
    bool decode(const L1sFrame& frame, const UtcTime& now, L1sReport& out);

private:
    bool decode_jma(const L1sFrame& f, const UtcTime& now, L1sReport& out);
    bool decode_dcx(const L1sFrame& f, const UtcTime& now, L1sReport& out);
    std::string nankai(const L1sFrame& f, const UtcTime& issued, L1sReport& out);

    // The pages of a Nankai Trough announcement received so far.
    uint64_t nankai_id_ = 0;
    int64_t nankai_time_ = 0;
    uint64_t nankai_have_ = 0;  // bit n: page n
    uint8_t nankai_text_[64][18] = {};
};

}  // namespace imdk
