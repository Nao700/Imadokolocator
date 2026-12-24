#include "imdk/l1s.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "l1s_areas.h"
#include "l1s_tables.h"

namespace imdk {

using namespace l1s;

namespace {

// ---- text ----

std::string number(uint64_t v) { return std::to_string(v); }

// Replaces the %d of a table's text.
std::string fill(const char* format, uint64_t code) {
    std::string s = format;
    const size_t at = s.find("%d");
    if (at != std::string::npos) s.replace(at, 2, number(code));
    return s;
}

template <class Row>
const char* find(const Row* rows, size_t count, uint64_t code) {
    size_t lo = 0, hi = count;
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (rows[mid].code < code)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < count && rows[lo].code == code ? rows[lo].text : nullptr;
}

std::string name(const Table& t, uint64_t code) {
    const char* s = t.rows ? find(t.rows, t.count, code) : find(t.wide_rows, t.wide_count, code);
    if (s) return s;
    if (t.prefixes && (s = find(t.prefixes, t.prefix_count, code / t.divisor)) != nullptr) return fill(s, code);
    return t.undefined ? fill(t.undefined, code) : std::string();
}

std::string decimal(double v, int digits) {
    char b[48];
    std::snprintf(b, sizeof b, "%.*f", digits, v);
    for (char* p = b; *p; ++p)
        if (*p == ',') *p = '.';  // the decimal point of the locale
    return b;
}

// ---- time ----

bool leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

int month_days(int y, int m) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return m == 2 && leap(y) ? 29 : days[m - 1];
}

// Days since 1970-01-01, by Howard Hinnant's civil calendar algorithm.
int64_t to_days(int y, int m, int d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int yoe = static_cast<int>(y - era * 400);
    const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

int64_t to_minutes(const UtcTime& t) { return (to_days(t.year, t.month, t.day) * 24 + t.hour) * 60 + t.minute; }

UtcTime from_minutes(int64_t v) {
    UtcTime t;
    int64_t days = v / 1440;
    int rest = static_cast<int>(v % 1440);
    if (rest < 0) {
        rest += 1440;
        --days;
    }
    t.hour = rest / 60;
    t.minute = rest % 60;
    days += 719468;
    const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    const int doe = static_cast<int>(days - era * 146097);
    const int yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int mp = (5 * doy + 2) / 153;
    t.day = doy - (153 * mp + 2) / 5 + 1;
    t.month = mp < 10 ? mp + 3 : mp - 9;
    t.year = static_cast<int>(yoe + era * 400) + (t.month <= 2);
    return t;
}

UtcTime jst(const UtcTime& t) { return from_minutes(to_minutes(t) + 9 * 60); }

std::string clock_ja(const UtcTime& t) { return number(t.hour) + "時" + number(t.minute) + "分"; }

// "22日9時15分", Japan time.
std::string day_time(const UtcTime& utc) {
    const UtcTime t = jst(utc);
    return number(t.day) + "日" + clock_ja(t);
}

// "12月22日9時15分", Japan time.
std::string month_day_time(const UtcTime& utc) { return number(jst(utc).month) + "月" + day_time(utc); }

// The time of issue, in the year that puts it closest to now.
bool issue_time(const L1sFrame& f, const UtcTime& now, UtcTime& t) {
    t.month = static_cast<int>(f.field(21, 4));
    t.day = static_cast<int>(f.field(25, 5));
    t.hour = static_cast<int>(f.field(30, 5));
    t.minute = static_cast<int>(f.field(35, 6));
    if (t.month < 1 || t.month > 12 || t.day < 1 || t.hour > 23 || t.minute > 59) return false;
    t.year = now.year;
    if (t.month - now.month > 6) --t.year;
    if (now.month - t.month > 6) ++t.year;
    if (t.month == 2 && t.day == 29)
        for (int i = 1; !leap(t.year) && i < 9; ++i) t.year += i % 2 ? -i : i;  // y-1, y+1, y-2, ...
    return t.day <= month_days(t.year, t.month);
}

struct DayHourMinute {
    int day, hour, minute;
    uint64_t raw;
    bool valid() const { return day >= 1 && hour <= 23 && minute <= 59; }
};

DayHourMinute day_hour_minute(const L1sFrame& f, int at) {
    return {static_cast<int>(f.field(at, 5)), static_cast<int>(f.field(at + 5, 5)),
            static_cast<int>(f.field(at + 10, 6)), f.field(at, 16)};
}

// A day of the month, taken in the month that puts it closest to the issue.
std::string event_time(const L1sFrame& f, int at, const UtcTime& issued, const char* undefined) {
    const DayHourMinute v = day_hour_minute(f, at);
    if (!v.valid()) return fill(undefined, v.raw);
    UtcTime t = {issued.year, issued.month, v.day, v.hour, v.minute};
    if (v.day - issued.day > 15 && --t.month == 0) {
        t.month = 12;
        --t.year;
    }
    if (issued.day - v.day > 15 && ++t.month == 13) {
        t.month = 1;
        ++t.year;
    }
    return v.day > month_days(t.year, t.month) ? fill(undefined, v.raw) : day_time(t);
}

// ---- fields shared by several reports ----

std::string notices(const L1sFrame& f) {
    std::string s;
    for (int i = 0; i < 3; ++i) {
        const uint64_t code = f.field(53 + i * 9, 9);
        if (!code) break;
        if (i) s += "\n";
        s += name(kNotice, code);
    }
    return s;
}

std::string depth(uint64_t v) {
    if (v <= 500) return number(v) + "km";
    if (v == 501) return "500kmより深い";
    return v == 511 ? "不明" : fill("深さ(コード番号：%d)", v);
}

std::string magnitude(uint64_t v, bool hypocenter) {
    if (v >= 1 && v <= 100) return number(v / 10) + "." + number(v % 10);
    if (v == 101) return "10.0より大きい";
    if (v == 126 && hypocenter) return "不明(8.0より大きい)";
    return v == 127 ? "不明" : fill("マグニチュード(コード番号：%d)", v);
}

std::string position(const L1sFrame& f, int at) {
    const uint64_t d1 = f.field(at + 1, 7), m1 = f.field(at + 8, 6), s1 = f.field(at + 14, 6);
    const uint64_t d2 = f.field(at + 21, 8), m2 = f.field(at + 29, 6), s2 = f.field(at + 35, 6);
    if (d1 > 89 || m1 > 59 || s1 > 59 || d2 > 179 || m2 > 59 || s2 > 59)
        return fill("緯度・経度(コード番号：%d)", f.field(at, 41));
    return (f.field(at, 1) ? "南緯" : "北緯") + number(d1) + "度" + number(m1) + "分" + number(s1) + "秒 " +
           (f.field(at + 20, 1) ? "西経" : "東経") + number(d2) + "度" + number(m2) + "分" + number(s2) + "秒";
}

std::string local_governments(const L1sFrame& f) {
    std::string s;
    for (int i = 0; i < 5; ++i) {
        const uint64_t code = f.field(88 + i * 23, 23);
        if (!code) break;
        if (i) s += "、";
        s += name(kLocalGovernment, code);
    }
    return s;
}

// ---- where a report applies ----

void add_area(L1sReport& out, AreaKind kind, uint64_t code) {
    for (const AlertArea& a : out.areas)
        if (a.kind == kind && a.code == code) return;
    out.areas.push_back({kind, static_cast<uint32_t>(code)});
}

// A local government code; those that end in 000 are the prefectures.
void add_city(L1sReport& out, uint64_t code) {
    if (code % 1000)
        add_area(out, AreaKind::City, code);
    else
        add_area(out, AreaKind::Prefecture, code / 1000);
}

void add_position(L1sReport& out, const L1sFrame& f, int at, AlertPoint kind) {
    const double lat = f.field(at + 1, 7) + f.field(at + 8, 6) / 60.0 + f.field(at + 14, 6) / 3600.0;
    const double lon = f.field(at + 21, 8) + f.field(at + 29, 6) / 60.0 + f.field(at + 35, 6) / 3600.0;
    if (lat > 90 || lon > 180) return;
    out.point = kind;
    out.lat = f.field(at, 1) ? -lat : lat;
    out.lon = f.field(at + 20, 1) ? -lon : lon;
}

void add_volcano(L1sReport& out, uint64_t code) {
    for (size_t i = 0; i < kVolcanoCount; ++i) {
        if (kVolcanoes[i].code != code) continue;
        out.point = AlertPoint::Volcano;
        out.lat = kVolcanoes[i].lat;
        out.lon = kVolcanoes[i].lon;
    }
}

// Rivers are known by prefecture, the large ones only by region.
void add_river(L1sReport& out, uint64_t code) {
    static const uint8_t regions[10][2] = {{47, 47}, {1, 1},   {2, 7},   {8, 14},  {15, 18},
                                           {20, 24}, {25, 30}, {31, 35}, {36, 39}, {40, 46}};
    const uint64_t region = code / 10000000000ull;
    if (region >= 1 && region <= 47) add_area(out, AreaKind::InPrefecture, region);
    if (region < 80 || region > 89) return;
    for (int p = regions[region - 80][0]; p <= regions[region - 80][1]; ++p) add_area(out, AreaKind::InPrefecture, p);
    if (region == 83) add_area(out, AreaKind::InPrefecture, 19);  // Yamanashi
}

void find_areas(const L1sFrame& f, uint64_t category, L1sReport& out) {
    switch (category) {
        case 1:
            for (int i = 0; i < 80; ++i)
                if (f.field(130 + i, 1)) add_area(out, AreaKind::Eew, static_cast<uint64_t>(i) + 1);
            break;
        case 2: add_position(out, f, 122, AlertPoint::Hypocenter); break;
        case 3:
            for (int at = 69; at < 69 + 16 * 9 && f.field(at, 9); at += 9)
                add_area(out, AreaKind::InPrefecture, f.field(at + 3, 6));
            break;
        case 5:
            for (int at = 84; at < 84 + 5 * 26 && f.field(at, 26); at += 26)
                add_area(out, AreaKind::Tsunami, f.field(at + 16, 10));
            break;
        case 8:
            add_volcano(out, f.field(76, 12));
            for (int i = 0; i < 5 && f.field(88 + i * 23, 23); ++i) add_city(out, f.field(88 + i * 23, 23) / 100);
            break;
        case 9:
            add_volcano(out, f.field(71, 12));
            for (int at = 83; at < 83 + 4 * 29 && f.field(at, 29); at += 29) add_city(out, f.field(at + 6, 23) / 100);
            break;
        case 10:
            for (int at = 56; at < 56 + 6 * 24 && f.field(at, 24); at += 24)
                add_area(out, AreaKind::Weather, f.field(at + 5, 19));
            break;
        case 11:
            for (int at = 53; at < 53 + 3 * 44 && f.field(at, 44); at += 44) add_river(out, f.field(at + 4, 40));
            break;
        case 12: add_position(out, f, 102, AlertPoint::Typhoon); break;
        case 14:
            for (int at = 53; at < 53 + 8 * 19 && f.field(at, 19); at += 19)
                add_area(out, AreaKind::Marine, f.field(at + 5, 14));
            break;
    }
}

// ---- the reports, by disaster category ----

std::string eew(const L1sFrame& f, const UtcTime& issued) {
    const uint64_t dep = f.field(96, 9), mag = f.field(105, 7), low = f.field(47, 3), high = f.field(50, 3);
    // This pair means that the hypocenter is only an assumption.
    const char* assumed = dep == 10 && mag == 10 ? "(仮定震源要素)" : "";
    std::string s = "緊急地震速報\n" + notices(f) + "\n\n発表時刻: " + month_day_time(issued) +
                    "\n\n震央地名: " + name(kEpicenter, f.field(112, 10)) +
                    "\n地震発生時刻: " + event_time(f, 80, issued, "地震発生時刻(コード番号：%d)") + "\n深さ: " +
                    depth(dep) + assumed + "\nマグニチュード: " + magnitude(mag, false) + assumed +
                    "\n震度(下限): " + name(kIntensityLower, f.field(122, 4)) +
                    "\n震度(上限): " + name(kIntensityUpper, f.field(126, 4)) + "\n";
    if (low) s += "長周期地震動階級(下限): " + name(kLongPeriodLower, low) + "\n";
    if (high) s += "長周期地震動階級(上限): " + name(kLongPeriodUpper, high) + "\n";
    bool first = true;
    for (int i = 0; i < 80; ++i) {
        if (!f.field(130 + i, 1)) continue;
        if (!first) s += "、";
        first = false;
        s += name(kEewRegion, static_cast<uint64_t>(i) + 1);
    }
    return s;
}

std::string hypocenter(const L1sFrame& f, const UtcTime& issued) {
    return event_time(f, 80, issued, "地震発生時刻(コード番号：%d)") + "ころ、地震がありました。\n" + notices(f) +
           "\n\n発表時刻: " + month_day_time(issued) + "\n\n震央地名: " + name(kEpicenter, f.field(112, 10)) +
           "\n緯度・経度: " + position(f, 122) + "\n深さ: " + depth(f.field(96, 9)) +
           "\nマグニチュード: " + magnitude(f.field(105, 7), true);
}

std::string intensity(const L1sFrame& f, const UtcTime& issued) {
    std::string s = event_time(f, 53, issued, "地震発生時刻(コード番号：%d)") +
                    "ころ、地震による強い揺れを感じました。\n\n発表時刻: " + month_day_time(issued);
    for (int at = 69; at < 69 + 16 * 9 && f.field(at, 9); at += 9)
        s += "\n\n震度: " + name(kIntensity, f.field(at, 3)) + "\n" + name(kPrefecture, f.field(at + 3, 6));
    return s;
}

// Day (0: the day of issue, 1: the next), hour and minute.
bool arrival(const L1sFrame& f, int at, const UtcTime& issued, UtcTime& t) {
    const int hour = static_cast<int>(f.field(at + 1, 5)), minute = static_cast<int>(f.field(at + 6, 6));
    if (hour > 23 || minute > 59) return false;
    t = from_minutes(to_minutes(issued) + (f.field(at, 1) ? 1440 : 0));
    t.hour = hour;
    t.minute = minute;
    return true;
}

std::string tsunami(const L1sFrame& f, const UtcTime& issued) {
    std::string s = name(kTsunamiWarning, f.field(80, 4)) + "を発表しました。\n" + notices(f) +
                    "\n\n発表時刻: " + month_day_time(issued);
    for (int at = 84; at < 84 + 5 * 26 && f.field(at, 26); at += 26) {
        const uint64_t raw = f.field(at, 12);
        UtcTime t;
        std::string when;
        if ((raw & 0x7FF) == 0x7FF)
            when = "津波到達中と推測";
        else if (raw == (30 << 6 | 62))
            when = "該当情報なし";
        else
            when = arrival(f, at, issued, t) ? day_time(t) : fill("津波到達予想時刻(コード番号：%d)", raw);
        s += "\n\n津波到達予想時刻: " + when + "\n津波の高さ: " + name(kTsunamiHeight, f.field(at + 12, 4)) + "\n" +
             name(kTsunamiRegion, f.field(at + 16, 10));
    }
    return s;
}

// This bulletin is defined in English only.
std::string pacific_tsunami(const L1sFrame& f, const UtcTime& issued) {
    char b[40];
    std::snprintf(b, sizeof b, "--%02d-%02dT%02d:%02dZ", issued.month, issued.day, issued.hour, issued.minute);
    std::string s = name(kTsunamigenicEn, f.field(53, 3)) + ".\n\nTime of Issue: " + b;
    for (int at = 56; at < 56 + 5 * 28 && f.field(at, 28); at += 28) {
        const uint64_t raw = f.field(at, 12);
        UtcTime t;
        std::string when;
        if ((raw & 0x7FF) == 0x7FF) {
            when = "Arrived or Unknown";
        } else if (arrival(f, at, issued, t)) {
            std::snprintf(b, sizeof b, "---%02dT%02d:%02dZ", t.day, t.hour, t.minute);
            when = b;
        } else {
            when = fill("Undefined Expected Tsunami Arrival Time (Code: %d)", raw);
        }
        s += "\n\nExpected Tsunami Arrival Time: " + when + "\nTsunami Height: " +
             name(kPacificHeightEn, f.field(at + 12, 9)) + "\nCoastal Region: " +
             name(kCoastalRegionEn, f.field(at + 21, 7));
    }
    return s;
}

// The ambiguity says which parts of the time are meant.
std::string activity_time(const L1sFrame& f, const UtcTime& issued) {
    const uint64_t ambiguity = f.field(50, 3);
    if (ambiguity >= 6) return {};
    DayHourMinute v = day_hour_minute(f, 53);
    if (ambiguity == 5) v.hour = 0;
    if (ambiguity >= 4) v.minute = 0;
    if (!v.valid()) return "日時: " + fill("日時(コード番号：%d)", v.raw) + "\n";
    // The latest such day that is not after the issue.
    UtcTime t = {issued.year, issued.month, v.day, v.hour, v.minute};
    bool back = v.day > issued.day;
    while (back || t.day > month_days(t.year, t.month)) {
        back = false;
        if (--t.month == 0) {
            t.month = 12;
            --t.year;
        }
    }
    std::string s = "日時: ";
    if (ambiguity == 5)  // only the UTC day is known
        s += number(t.month) + "月" + number(t.day) + "日頃";
    else if (ambiguity == 4)
        s += number(jst(t).month) + "月" + number(jst(t).day) + "日" + number(jst(t).hour) + "時頃";
    else
        s += month_day_time(t) + (ambiguity ? "頃" : "");
    return s + "\n";
}

std::string volcano(const L1sFrame& f, const UtcTime& issued) {
    return "火山に関連する情報をお知らせします。\n\n発表時刻: " + month_day_time(issued) + "\n\n火山名: " +
           name(kVolcano, f.field(76, 12)) + "\n" + activity_time(f, issued) + "現象: " +
           name(kVolcanicWarning, f.field(69, 7)) + "\n\n" + local_governments(f);
}

std::string ash_fall(const L1sFrame& f, const UtcTime& issued) {
    std::string s = "降灰に関連する情報をお知らせします。\n\n発表時刻: " + month_day_time(issued) + "\n\n" +
                    name(kAshFallType, f.field(69, 2)) + "\n火山名: " + name(kVolcano, f.field(71, 12)) +
                    "\n日時: " + event_time(f, 53, issued, "日時(コード番号：%d)");
    for (int at = 83; at < 83 + 4 * 29 && f.field(at, 29); at += 29)
        s += "\n\n基点時刻からの時間: " + name(kAshFallTime, f.field(at, 3)) + "\n現象: " +
             name(kAshFallWarning, f.field(at + 3, 3)) + "\n" + name(kLocalGovernment, f.field(at + 6, 23));
    return s;
}

std::string weather(const L1sFrame& f, const UtcTime& issued) {
    std::string s = "気象に関連する情報をお知らせします。\n\n発表時刻: " + month_day_time(issued);
    const std::string state = name(kWeatherState, f.field(53, 3));
    for (int at = 56; at < 56 + 6 * 24 && f.field(at, 24); at += 24)
        s += "\n\n警報等情報要素: " + name(kWeatherKind, f.field(at, 5)) + "(" + state + ")\n" +
             name(kWeatherRegion, f.field(at + 5, 19));
    return s;
}

std::string flood(const L1sFrame& f, const UtcTime& issued) {
    std::string s = "河川の氾濫に関連する情報をお知らせします。\n\n発表時刻: " + month_day_time(issued);
    for (int at = 53; at < 53 + 3 * 44 && f.field(at, 44); at += 44)
        s += "\n\n警報レベル: " + name(kFloodLevel, f.field(at, 4)) + "\n" + name(kFloodRegion, f.field(at + 4, 40));
    return s;
}

std::string typhoon(const L1sFrame& f, const UtcTime& issued) {
    const uint64_t no = f.field(87, 7), hpa = f.field(143, 11), wind = f.field(154, 7), gust = f.field(161, 7);
    const auto speed = [](uint64_t v, const char* undefined) {
        if (v == 0) return std::string("不明");
        return v >= 15 && v <= 105 ? number(v) + "m/s" : fill(undefined, v);
    };
    return "台風解析・予報情報が発表されました。\n\n発表時刻: " + month_day_time(issued) + "\n\n台風番号: " +
           (no >= 1 && no <= 99 ? number(no) + "号" : fill("台風番号(コード番号：%d)", no)) + "\n基点時刻: " +
           event_time(f, 53, issued, "基点時刻(コード番号：%d)") + "\n基点時刻分類: " +
           name(kTyphoonTimeType, f.field(69, 3)) + "\n情報の基点時刻(実況)からの経過時間: " +
           number(f.field(80, 7)) + "時間後\n大きさ: " + name(kTyphoonScale, f.field(94, 4)) + "\n強さ: " +
           name(kTyphoonIntensity, f.field(98, 4)) + "\n緯度・経度: " + position(f, 102) + "\n中心気圧: " +
           (hpa <= 1100 ? number(hpa) + "hPa" : fill("中心気圧(コード番号：%d)", hpa)) + "\n最大風速: " +
           speed(wind, "最大風速(コード番号：%d)") + "\n最大瞬間風速: " + speed(gust, "最大瞬間風速(コード番号：%d)");
}

std::string marine(const L1sFrame& f, const UtcTime& issued) {
    std::string s = "海上警報が発表されました。\n\n発表時刻: " + month_day_time(issued);
    for (int at = 53; at < 53 + 8 * 19 && f.field(at, 19); at += 19)
        s += "\n\n警報等情報要素: " + name(kMarineWarning, f.field(at, 5)) + "\n" +
             name(kMarineRegion, f.field(at + 5, 14));
    return s;
}

const char* jma_title(uint64_t category) {
    switch (category) {
        case 1: return "緊急地震速報";
        case 2: return "震源に関する情報";
        case 3: return "震度に関する情報";
        case 4: return "南海トラフ地震に関連する情報";
        case 6: return "北西太平洋津波情報";
        case 8: return "火山に関する情報";
        case 9: return "降灰予報";
        case 10: return "気象警報・注意報など";
        case 11: return "洪水予報";
        case 12: return "台風情報";
        case 14: return "海上警報";
    }
    return "";
}

// ---- type 44 ----

const char* const kHazards[] = {
    "", "空襲", "ITシステムへの攻撃", "核攻撃", "生物災害", "化学災害", "爆発物の危険", "隕石の落下", "ミサイル攻撃",
    "核の危険", "原子力発電所の事故", "放射線の危険", "人工衛星などの落下", "サイレンの試験", "酸性雨", "大気汚染",
    "飲料水の汚染", "ガス漏れ", "海洋汚染", "騒音", "害虫の大量発生", "河川の汚染", "浮遊粉じん", "紫外線", "大火災",
    "消防隊の出動", "火災によるガス", "林野火災", "煙", "悪臭", "火災の危険", "建物・工場の火災", "降灰", "雪崩の危険",
    "地割れ・陥没", "土石流", "地震", "磁気嵐・太陽嵐", "氷河の崩落", "土砂災害", "溶岩流", "火砕流", "雪の吹きだまり",
    "高波", "津波", "火山泥流", "噴火", "暴風・波浪・高潮", "家畜の伝染病", "食品の安全", "健康被害", "感染症の大流行",
    "有害生物の発生", "感染の危険", "建物の倒壊", "緊急通報番号の障害", "ガスの供給停止", "ITシステムの障害", "停電",
    "汚水の流出", "電話回線の障害", "路面の凍結", "沿岸の浸水", "寒波", "デレチョ（広域の暴風）", "干ばつ", "砂嵐",
    "流氷・氷山", "洪水", "濃霧", "ひょう", "熱波", "雷", "花粉", "大雨", "吹雪", "大雪", "嵐・雷雨", "雪解け", "竜巻",
    "ハリケーン", "強い冷え込み・霜", "台風", "ダムの決壊", "堤防の決壊", "不発弾などの処理", "工場の事故", "地雷",
    "爆弾・弾薬の発見", "デモ", "危険物の事故", "生命に危険が及ぶ状況", "大規模な催し", "行方不明・誘拐", "爆発の危険",
    "安全に関する警告", "未確認の飛行物体", "未確認の動物", "化学攻撃", "ゲリラ攻撃", "ハイジャック", "銃撃などの危険",
    "特殊部隊による攻撃", "テロ", "航空機の墜落", "橋の崩落", "危険物輸送の事故", "内陸水路の事故", "海難・海上保安",
    "油の流出", "道路の事故", "鉄道の事故", "トンネルの事故", "試験放送",
};
static_assert(std::size(kHazards) == 114, "one name for every A4 code");

const char* const kPrefectures[] = {
    "北海道", "青森県", "岩手県", "宮城県", "秋田県", "山形県", "福島県", "茨城県", "栃木県", "群馬県", "埼玉県", "千葉県",
    "東京都", "神奈川県", "新潟県", "富山県", "石川県", "福井県", "山梨県", "長野県", "岐阜県", "静岡県", "愛知県",
    "三重県", "滋賀県", "京都府", "大阪府", "兵庫県", "奈良県", "和歌山県", "鳥取県", "島根県", "岡山県", "広島県",
    "山口県", "徳島県", "香川県", "愛媛県", "高知県", "福岡県", "佐賀県", "長崎県", "熊本県", "大分県", "宮崎県",
    "鹿児島県", "沖縄県",
};
static_assert(std::size(kPrefectures) == 47, "one name for every prefecture");

// Semi-axis lengths grow geometrically from 0.2162 km to 2500 km.
double semi_axis_km(uint64_t code) {
    const double low = std::log10(216.2), high = std::log10(2500000.0);
    return std::pow(10.0, low + static_cast<double>(code) * (high - low) / 31) / 1000;
}

}  // namespace

uint64_t L1sFrame::field(int first, int count) const {
    uint64_t v = 0;
    for (int i = first; i < first + count; ++i) v = v << 1 | (bits[i / 8] >> (7 - i % 8) & 1);
    return v;
}

// CRC-24Q over the first 226 bits.
bool L1sFrame::crc_ok() const {
    uint32_t crc = 0;
    for (int i = 0; i < 226; ++i) {
        const uint32_t bit = bits[i / 8] >> (7 - i % 8) & 1u;
        crc = (crc << 1) ^ (((crc >> 23) ^ bit) & 1u ? 0x864CFBu : 0u);
    }
    return (crc & 0xFFFFFF) == field(226, 24);
}

bool L1sDecoder::decode(const L1sFrame& f, const UtcTime& now, L1sReport& out) {
    out = L1sReport();
    if (!f.crc_ok()) return false;
    switch (f.field(8, 6)) {
        case 43: return decode_jma(f, now, out);
        case 44: return decode_dcx(f, now, out);
    }
    return false;
}

static std::string make_key(const L1sFrame& f, int first, int last) {
    std::string key = "44:";
    if (f.field(8, 6) == 43) key = "43:";
    char b[3];
    for (int at = first; at < last; at += 8) {
        std::snprintf(b, sizeof b, "%02x", static_cast<unsigned>(f.field(at, at + 8 > last ? last - at : 8)));
        key += b;
    }
    return key;
}

std::string L1sDecoder::nankai(const L1sFrame& f, const UtcTime& issued, L1sReport& out) {
    const uint64_t serial = f.field(53, 4), page = f.field(201, 6), total = f.field(207, 6);
    std::string s = "南海トラフ地震に関連する情報が発表されました。\n\n発表時刻: " + month_day_time(issued) +
                    "\n地震関連情報: " + name(kNankaiSerial, serial) + "\n";
    if (page < 1 || total < 1 || page > total) return s + fill("ページ番号・総ページ数(コード番号：%d)", f.field(201, 12));

    // Everything but the text and the page number identifies the announcement.
    const uint64_t id = f.field(14, 43) << 6 | total;
    const int64_t time = to_minutes(issued);
    out.key = "43:nankai:" + number(id);
    uint8_t text[18];
    for (int i = 0; i < 18; ++i) text[i] = static_cast<uint8_t>(f.field(57 + i * 8, 8));
    if (nankai_have_ && id != nankai_id_ && time < nankai_time_)
        return s + "受信中 (" + number(page) + ") [-/" + number(total) + "]";  // older than the one being put together
    const bool changed = (nankai_have_ >> page & 1) && std::memcmp(nankai_text_[page], text, sizeof text) != 0;
    if (id != nankai_id_ || changed) nankai_have_ = 0;
    nankai_id_ = id;
    nankai_time_ = time;
    nankai_have_ |= 1ull << page;
    std::memcpy(nankai_text_[page], text, sizeof text);

    uint64_t have = 0;
    for (uint64_t p = 1; p <= total; ++p) have += nankai_have_ >> p & 1;
    if (have < total) return s + "受信中 (" + number(page) + ") [" + number(have) + "/" + number(total) + "]";
    for (uint64_t p = 1; p <= total; ++p)
        for (uint8_t c : nankai_text_[p])
            if (c) s += static_cast<char>(c);
    return s;
}

bool L1sDecoder::decode_jma(const L1sFrame& f, const UtcTime& now, L1sReport& out) {
    const uint64_t classification = f.field(14, 3), category = f.field(17, 4), type = f.field(41, 2);
    if (f.field(214, 6) != 1 || !issue_time(f, now, out.time)) return false;
    out.key = make_key(f, 14, 214);

    const UtcTime& t = out.time;
    std::string body;
    switch (category) {
        case 1: body = eew(f, t); break;
        case 2: body = hypocenter(f, t); break;
        case 3: body = intensity(f, t); break;
        case 4: body = nankai(f, t, out); break;
        case 5: body = tsunami(f, t); break;
        case 6: body = pacific_tsunami(f, t); break;
        case 8: body = volcano(f, t); break;
        case 9: body = ash_fall(f, t); break;
        case 10: body = weather(f, t); break;
        case 11: body = flood(f, t); break;
        case 12: body = typhoon(f, t); break;
        case 14: body = marine(f, t); break;
        default: return false;
    }
    find_areas(f, category, out);

    out.test = classification == 7;
    out.cancelled = type == 2 || (category == 5 && f.field(80, 4) == 2);  // tsunami: warning lifted
    out.kind = 4300 + static_cast<int>(category);
    if (!out.test && !out.cancelled && classification == 1) out.level = AlertLevel::Emergency;
    if (!out.test && !out.cancelled && classification == 2) out.level = AlertLevel::Warning;
    out.title = category == 5 ? "津波：" + name(kTsunamiWarning, f.field(80, 4)) : jma_title(category);
    if (category == 6) {
        out.text = "JMA-DC Report (Northwest Pacific Tsunami) (" + name(kInformationTypeEn, type) + ") (" +
                   name(kReportClassificationEn, classification) + ")";
        if (out.test)
            out.text += "\n*** TRAINING/TEST ***";
        else if (type == 2)
            out.text += "\n*** CANCELLATION ***";
    } else {
        out.text = "防災気象情報(" + name(kDisasterCategory, category) + ")(" + name(kInformationType, type) + ")(" +
                   name(kReportClassification, classification) + ")";
        if (out.test)
            out.text += "\n*** これは訓練です ***";
        else if (type == 2)
            out.text += "\n*** 取り消しされました ***";
    }
    out.text += "\n" + body;
    return true;
}

bool L1sDecoder::decode_dcx(const L1sFrame& f, const UtcTime& now, L1sReport& out) {
    const uint64_t kind = f.field(24, 2), provider = f.field(35, 5), hazard = f.field(40, 7), severity = f.field(47, 2);
    const uint64_t onset = f.field(50, 14);
    // An empty message has nothing but the country; the version may follow.
    if (f.field(26, 9) != 111 || provider < 1 || provider > 4) return false;
    out.key = make_key(f, 24, 214);
    const bool j_alert = provider == 2 || provider == 3;

    out.test = kind == 0;
    out.cancelled = kind == 3;
    out.kind = 4400 + static_cast<int>(hazard);
    if (!out.test && !out.cancelled) {
        if (j_alert || severity == 3)
            out.level = AlertLevel::Emergency;
        else if (severity == 2)
            out.level = AlertLevel::Warning;
    }
    static const char* const providers[] = {"", "Lアラート", "Jアラート（消防庁）", "Jアラート（関係省庁）", "地方公共団体"};
    static const char* const kinds[] = {"試験", "警報", "続報", "解除"};
    static const char* const severities[] = {"不明", "中程度（生命・財産への危険の可能性）", "重大（生命・財産への大きな危険）",
                                             "極めて重大（生命・財産への非常に大きな危険）"};
    static const char* const durations[] = {"", "6時間未満", "6時間以上12時間未満", "12時間以上24時間未満"};
    const std::string what = hazard && hazard < std::size(kHazards) ? kHazards[hazard]
                                                                   : fill("種別(コード番号：%d)", hazard);
    out.title = std::string(j_alert ? "Jアラート" : providers[provider]) + "：" + what;
    std::string& s = out.text;
    s = std::string(providers[provider]) + "(" + kinds[kind] + ")";
    if (out.test) s += "\n*** これは試験です ***";
    s += "\n種別: " + what + "\n深刻度: " + severities[severity];
    if (onset >= 1 && onset <= 10080) {
        // Minutes since Monday 00:00 UTC of this week, or of the next one.
        const int64_t today = to_days(now.year, now.month, now.day);
        const int64_t monday = today - (today + 3) % 7;  // 1970-01-01 was a Thursday
        const UtcTime t = from_minutes((monday + (f.field(49, 1) ? 7 : 0)) * 1440 + static_cast<int64_t>(onset) - 1);
        s += "\n発生時刻: " + month_day_time(t);
    }
    if (f.field(64, 2)) s += std::string("\n継続見込み: ") + durations[f.field(64, 2)];
    // Only the first version of the Japanese instructions is defined.
    if (f.field(66, 1) && !f.field(67, 3)) s += "\n指示: " + name(kInstruction, f.field(70, 10));

    std::string areas;
    const auto add = [&areas](const std::string& a) { areas += (areas.empty() ? "" : "、") + a; };
    const bool ellipse = !j_alert && f.field(80, 49);
    if (j_alert) {
        if (f.field(146, 1)) {
            for (int i = 0; i < 4; ++i)
                if (const uint64_t code = f.field(147 + i * 16, 16)) {
                    add(name(kMunicipality, code));
                    add_city(out, code);
                }
        } else {
            // 47 prefectures, Hokkaido in the last bit.
            for (int i = 0; i < 47; ++i)
                if (f.field(147 + 46 - i, 1)) {
                    add(kPrefectures[i]);
                    add_area(out, AreaKind::Prefecture, static_cast<uint64_t>(i) + 1);
                }
        }
    } else if (provider == 4 || !ellipse) {
        if (const uint64_t code = f.field(146, 16)) {
            add(name(kMunicipality, code));
            add_city(out, code);
        }
    }
    if (!areas.empty()) s += "\n対象地域: " + areas;
    if (ellipse) {
        const double lat = -90 + 180.0 / 0xFFFF * static_cast<double>(f.field(80, 16));
        const double lon = -180 + 360.0 / 0x1FFFF * static_cast<double>(f.field(96, 17));
        out.point = AlertPoint::Ellipse;
        out.lat = lat;
        out.lon = lon;
        out.major_km = semi_axis_km(f.field(113, 5));
        out.minor_km = semi_axis_km(f.field(118, 5));
        out.azimuth_deg = -90 + 180.0 / 64 * static_cast<double>(f.field(123, 6));
        s += std::string("\n対象範囲: ") + (lat < 0 ? "南緯" : "北緯") + decimal(std::fabs(lat), 3) + "度 " +
             (lon < 0 ? "西経" : "東経") + decimal(std::fabs(lon), 3) + "度を中心に 長半径" +
             decimal(out.major_km, 1) + "km 短半径" + decimal(out.minor_km, 1) + "km";
    }
    return true;
}

}  // namespace imdk
