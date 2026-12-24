#include "imdk/spot_files.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "imdk/geo.h"

namespace imdk {

namespace {

constexpr uint32_t kHeaderSize = 24, kRecordSize = 24;
// The same box as JAPAN_BBOX in build_data.py.
constexpr double kMinLat = 20.0, kMinLon = 122.0, kMaxLat = 46.5, kMaxLon = 154.5;

struct Record {
    int32_t lat, lon;
    uint8_t type, points;
    int16_t alt;
    uint32_t ref, name, area;  // offsets of the texts
};

void put16(std::string& s, uint16_t v) {
    s += static_cast<char>(v & 255);
    s += static_cast<char>(v >> 8);
}

void put32(std::string& s, uint32_t v) {
    put16(s, static_cast<uint16_t>(v & 0xFFFF));
    put16(s, static_cast<uint16_t>(v >> 16));
}

std::string write_file(std::vector<Record>& records, const std::string& texts) {
    if (records.empty()) return {};
    std::stable_sort(records.begin(), records.end(), [](const Record& a, const Record& b) {
        return a.lat != b.lat ? a.lat < b.lat : a.lon < b.lon;
    });
    std::string out = "IMDKSPOT";
    out.reserve(kHeaderSize + records.size() * kRecordSize + texts.size());
    put16(out, 1);
    put16(out, 0);
    put32(out, static_cast<uint32_t>(records.size()));
    put32(out, kHeaderSize);
    put32(out, kHeaderSize + static_cast<uint32_t>(records.size()) * kRecordSize);
    for (const Record& r : records) {
        put32(out, static_cast<uint32_t>(r.lat));
        put32(out, static_cast<uint32_t>(r.lon));
        out += static_cast<char>(r.type);
        out += static_cast<char>(r.points);
        put16(out, static_cast<uint16_t>(r.alt));
        put32(out, r.ref);
        put32(out, r.name);
        put32(out, r.area);
    }
    return out + texts;
}

// Reads the next line of the CSV. Texts in quotes can have commas, line breaks and "" for a quote.
bool next_row(const std::string& csv, size_t& at, std::vector<std::string>& row) {
    row.clear();
    if (at >= csv.size()) return false;
    std::string field;
    bool quoted = false;
    for (; at < csv.size(); ++at) {
        const char c = csv[at];
        if (quoted) {
            if (c != '"') {
                field += c;
            } else if (at + 1 < csv.size() && csv[at + 1] == '"') {
                field += '"';
                ++at;
            } else {
                quoted = false;
            }
        } else if (c == '"') {
            quoted = true;
        } else if (c == ',') {
            row.push_back(std::move(field));
            field.clear();
        } else if (c == '\n') {
            ++at;
            break;
        } else if (c != '\r') {
            field += c;
        }
    }
    row.push_back(std::move(field));
    return true;
}

std::string strip(const std::string& s) {
    const char* const space = " \t\r\n";
    const size_t a = s.find_first_not_of(space);
    return a == std::string::npos ? std::string() : s.substr(a, s.find_last_not_of(space) - a + 1);
}

bool number(const std::string& s, double& v) {
    const std::string t = strip(s);
    char* end = nullptr;
    v = std::strtod(t.c_str(), &end);
    return !t.empty() && *end == 0 && std::isfinite(v);
}

// 31/12/2099 -> 20991231, 0 when it is not a date.
int date(const std::string& s) {
    int v[3] = {0, 0, 0}, n = 0;
    for (char c : strip(s)) {
        if (c == '/') {
            if (++n > 2) return 0;
        } else if (c >= '0' && c <= '9' && v[n] < 10000) {
            v[n] = v[n] * 10 + (c - '0');
        } else {
            return 0;
        }
    }
    return n == 2 && v[0] && v[1] && v[2] ? v[2] * 10000 + v[1] * 100 + v[0] : 0;
}

class Texts {
public:
    uint32_t add(const std::string& s) {
        const auto r = index_.emplace(s, static_cast<uint32_t>(bytes.size()));
        if (r.second) bytes.append(s.c_str(), std::strlen(s.c_str()) + 1);
        return r.first->second;
    }
    std::string bytes = std::string(1, '\0');

private:
    std::unordered_map<std::string, uint32_t> index_{{"", 0}};
};

struct Header {
    uint32_t count, records, texts;
};

bool read_header(ByteSource& src, Header& h) {
    uint8_t b[kHeaderSize];
    if (!src.read(0, b, sizeof b) || std::memcmp(b, "IMDKSPOT", 8) != 0 || le16(b + 8) != 1) return false;
    h = {le32(b + 12), le32(b + 16), le32(b + 20)};
    return h.records + uint64_t{h.count} * kRecordSize <= src.size() && h.texts < src.size();
}

template <class F>
void each_record(ByteSource& src, const Header& h, F f) {
    uint8_t b[kRecordSize];
    for (uint32_t i = 0; i < h.count && src.read(h.records + i * kRecordSize, b, sizeof b); ++i) f(b);
}

}  // namespace

std::string spots_from_csv(const std::string& csv, SpotType type, int today) {
    const bool sota = type == kSota;
    enum { Ref, Name, Area, Lat, Lon, Active, Alt, Points, From, To, Columns };
    const char* const pota_names[Columns] = {"reference", "name", "locationDesc", "latitude", "longitude", "active", "", "", "", ""};
    const char* const sota_names[Columns] = {"SummitCode", "SummitName", "RegionName", "Latitude", "Longitude", "", "AltM", "Points", "ValidFrom", "ValidTo"};
    size_t column[Columns];

    // The list of SOTA has a title above the names of the columns.
    size_t at = csv.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
    std::vector<std::string> row;
    bool found = false;
    for (int line = 0; line < 5 && !found && next_row(csv, at, row); ++line) {
        found = true;
        for (int c = 0; c < Columns; ++c) {
            const char* name = (sota ? sota_names : pota_names)[c];
            column[c] = SIZE_MAX;
            for (size_t i = 0; *name && i < row.size(); ++i)
                if (strip(row[i]) == name) column[c] = i;
            if (*name && column[c] == SIZE_MAX) found = false;
        }
    }
    if (!found) return {};

    struct Found {
        Record r;
        std::string ref, name, area;
    };
    std::vector<Found> spots;
    const auto cell = [&](int c) { return column[c] < row.size() ? strip(row[column[c]]) : std::string(); };
    while (next_row(csv, at, row)) {
        double lat, lon, v;
        if (!number(cell(Lat), lat) || !number(cell(Lon), lon)) continue;
        if (lat < kMinLat || lat > kMaxLat || lon < kMinLon || lon > kMaxLon) continue;
        Found f{{to_micro(lat), to_micro(lon), static_cast<uint8_t>(type), 0, kAltUnknown, 0, 0, 0}, cell(Ref), cell(Name), cell(Area)};
        if (f.ref.empty()) continue;
        if (sota) {
            const int from = date(cell(From)), to = date(cell(To));
            if (from > today || (to && to < today)) continue;
            if (number(cell(Alt), v)) f.r.alt = static_cast<int16_t>(std::max(-32767.0, std::min(32767.0, v)));
            if (number(cell(Points), v)) f.r.points = static_cast<uint8_t>(std::max(0.0, std::min(255.0, v)));
        } else {
            const std::string active = cell(Active);
            if (active != "1" && active != "true" && active != "True") continue;
        }
        spots.push_back(std::move(f));
    }
    std::stable_sort(spots.begin(), spots.end(), [](const Found& a, const Found& b) {
        return a.r.lat != b.r.lat ? a.r.lat < b.r.lat : a.r.lon < b.r.lon;
    });
    Texts texts;
    std::vector<Record> records;
    for (Found& f : spots) {
        f.r.ref = texts.add(f.ref);
        f.r.name = texts.add(f.name);
        f.r.area = texts.add(f.area);
        records.push_back(f.r);
    }
    return write_file(records, texts.bytes);
}

std::string merge_spots(ByteSource* base, ByteSource* pota, ByteSource* sota) {
    unsigned wanted = kPotaMask | kSotaMask;  // still to be found
    std::vector<Record> records;
    std::string texts(1, '\0');
    const auto add = [&](ByteSource* src, unsigned mask) {
        Header h;
        if (!src || !mask || !read_header(*src, h)) return;
        const uint32_t shift = static_cast<uint32_t>(texts.size());
        std::string t(src->size() - h.texts, '\0');
        if (!src->read(h.texts, &t[0], t.size())) return;
        texts += t;
        texts += '\0';
        each_record(*src, h, [&](const uint8_t* b) {
            if (b[8] > 31 || !(mask >> b[8] & 1)) return;
            wanted &= ~(1u << b[8]);
            records.push_back({lei32(b), lei32(b + 4), b[8], b[9], static_cast<int16_t>(le16(b + 10)),
                               le32(b + 12) + shift, le32(b + 16) + shift, le32(b + 20) + shift});
        });
    };
    add(pota, kPotaMask);
    add(sota, kSotaMask);
    add(base, wanted);
    return write_file(records, texts);
}

uint32_t count_spots(ByteSource& src, SpotType type) {
    Header h;
    uint32_t n = 0;
    if (read_header(src, h)) each_record(src, h, [&](const uint8_t* b) { n += b[8] == type; });
    return n;
}

}  // namespace imdk
