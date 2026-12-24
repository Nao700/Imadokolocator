#include "imdk/nmea.h"

#include <cstring>

namespace imdk {

namespace {

int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

// strtod depends on the locale's decimal point, so numbers are read by hand.
bool number(const char* s, double& out) {
    const bool neg = *s == '-';
    if (*s == '-' || *s == '+') ++s;
    double v = 0, scale = 1;
    bool digits = false, frac = false;
    for (; *s; ++s) {
        if (*s == '.' && !frac) {
            frac = true;
        } else if (*s >= '0' && *s <= '9') {
            digits = true;
            v = v * 10 + (*s - '0');
            if (frac) scale *= 10;
        } else {
            return false;
        }
    }
    out = (neg ? -v : v) / scale;
    return digits;
}

// Six digits such as hhmmss or ddmmyy; anything after them is ignored.
bool three_pairs(const char* s, int& a, int& b, int& c) {
    for (int i = 0; i < 6; ++i)
        if (s[i] < '0' || s[i] > '9') return false;
    a = (s[0] - '0') * 10 + s[1] - '0';
    b = (s[2] - '0') * 10 + s[3] - '0';
    c = (s[4] - '0') * 10 + s[5] - '0';
    return true;
}

// (d)ddmm.mmmm with its hemisphere letter.
bool angle(const char* s, const char* hemi, char pos, char neg, double limit, double& out) {
    double v;
    if (*s == '-' || !number(s, v) || (hemi[0] != pos && hemi[0] != neg)) return false;
    const int deg = v < 100000 ? static_cast<int>(v / 100) : 1000;
    const double min = v - deg * 100.0;
    const double r = deg + min / 60.0;
    if (min >= 60 || r > limit) return false;
    out = hemi[0] == neg ? -r : r;
    return true;
}

}  // namespace

NmeaParser::Event NmeaParser::feed(char c) {
    if (c == '$') {
        active_ = true;
        len_ = 0;
        return Event::None;
    }
    if (!active_) return Event::None;
    if (c == '\r' || c == '\n') {
        active_ = false;
        return finish();
    }
    if (len_ + 1 >= sizeof line_ || c < 0x20 || c > 0x7E) {
        active_ = false;  // noise, or the wrong baud rate
        return Event::None;
    }
    line_[len_++] = c;
    return Event::None;
}

bool NmeaParser::set_position(char* const* f) {
    double lat, lon;
    if (!angle(f[0], f[1], 'N', 'S', 90, lat) || !angle(f[2], f[3], 'E', 'W', 180, lon)) return false;
    fix_.lat = lat;
    fix_.lon = lon;
    return true;
}

bool NmeaParser::set_time(const char* s) {
    int h, m, sec;
    if (!three_pairs(s, h, m, sec) || h > 23 || m > 59 || sec > 60) return false;
    fix_.hour = h;
    fix_.minute = m;
    fix_.second = sec;
    fix_.has_time = true;
    return true;
}

// The satellite (PRN - 128) and the 250 bits as 63 hexadecimal digits.
bool NmeaParser::set_l1s(const char* prn, const char* digits) {
    double sat;
    if (std::strlen(digits) != 63 || !number(prn, sat) || sat < 0 || sat > 127) return false;
    L1sFrame f;
    f.prn = 128 + static_cast<int>(sat);
    for (int i = 0; i < 63; ++i) {
        const int v = hex(digits[i]);
        if (v < 0) return false;
        f.bits[i / 2] = static_cast<uint8_t>(f.bits[i / 2] | v << (i % 2 ? 0 : 4));
    }
    f.bits[31] &= 0xC0;
    l1s_ = f;
    return true;
}

void NmeaParser::set_quality(const char* sats, const char* hdop, const char* alt) {
    double v;
    fix_.satellites = number(sats, v) && v >= 0 && v < 1000 ? static_cast<int>(v) : -1;
    fix_.hdop = number(hdop, v) ? v : -1;
    fix_.has_alt = number(alt, fix_.alt_m);
}

NmeaParser::Event NmeaParser::finish() {
    // "GNGGA,....*hh"
    if (len_ < 9 || line_[len_ - 3] != '*') return Event::None;
    const int hi = hex(line_[len_ - 2]), lo = hex(line_[len_ - 1]);
    uint8_t sum = 0;
    for (size_t i = 0; i < len_ - 3; ++i) sum ^= static_cast<uint8_t>(line_[i]);
    if (hi < 0 || lo < 0 || sum != (hi << 4 | lo)) return Event::None;
    line_[len_ - 3] = 0;

    static char empty[1] = {0};
    char* f[20];
    for (char*& p : f) p = empty;
    size_t n = 0;
    for (char* p = line_; p && n < 20;) {
        f[n++] = p;
        p = std::strchr(p, ',');
        if (p) *p++ = 0;
    }
    if (line_[0] == 'P' || std::strlen(f[0]) != 5) return Event::Sentence;  // proprietary
    if (std::strcmp(f[0], "QZQSM") == 0) return set_l1s(f[1], f[2]) ? Event::L1s : Event::Sentence;
    const char* type = f[0] + 2;

    if (std::strcmp(type, "GGA") == 0) {
        fix_.valid = f[6][0] >= '1' && f[6][0] <= '9' && set_position(f + 2);
        set_quality(f[7], f[8], f[9]);
        if (!has_rmc_) set_time(f[1]);
        return Event::Fix;
    }
    if (std::strcmp(type, "GNS") == 0) {
        // One mode letter per constellation; N means it is not used.
        fix_.valid = f[6][std::strspn(f[6], "N")] != 0 && set_position(f + 2);
        set_quality(f[7], f[8], f[9]);
        if (!has_rmc_) set_time(f[1]);
        return Event::Fix;
    }
    if (std::strcmp(type, "RMC") == 0) {
        fix_.valid = f[2][0] == 'A' && set_position(f + 3);
        int d, m, y;
        if (set_time(f[1]) && three_pairs(f[9], d, m, y) && d >= 1 && d <= 31 && m >= 1 && m <= 12) {
            fix_.day = d;
            fix_.month = m;
            fix_.year = 2000 + y;
            fix_.has_date = true;
            has_rmc_ = true;
        }
        return Event::Fix;
    }
    return Event::Sentence;
}

}  // namespace imdk
