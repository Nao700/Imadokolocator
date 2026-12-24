// Streaming NMEA 0183 parser (GGA, RMC and GNS from any talker, and QZQSM).
#pragma once

#include <cstddef>
#include <cstdint>

#include "imdk/l1s.h"

namespace imdk {

struct Fix {
    bool valid = false;  // the receiver has a position now
    double lat = 0, lon = 0;
    bool has_alt = false;
    double alt_m = 0;    // above mean sea level
    int satellites = -1;  // -1: unknown
    double hdop = -1;     // -1: unknown
    // UTC. The date comes from RMC only.
    bool has_time = false, has_date = false;
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
};

class NmeaParser {
public:
    enum class Event {
        None,
        Sentence,  // a sentence with a correct checksum that carries no position
        Fix,       // fix() was updated; check fix().valid
        L1s,       // a QZSS L1S message ($QZQSM): l1s()
    };

    Event feed(char c);
    const Fix& fix() const { return fix_; }
    const L1sFrame& l1s() const { return l1s_; }
    void reset() { *this = NmeaParser(); }

private:
    Event finish();
    bool set_l1s(const char* prn, const char* digits);
    bool set_position(char* const* f);
    bool set_time(const char* s);
    void set_quality(const char* sats, const char* hdop, const char* alt);

    char line_[128];  // NMEA allows 82; some receivers send longer ones
    size_t len_ = 0;
    bool active_ = false;
    bool has_rmc_ = false;
    Fix fix_;
    L1sFrame l1s_;
};

}  // namespace imdk
