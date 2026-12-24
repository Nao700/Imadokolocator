// The shared core for Core.kt. Texts cross as UTF-8 bytes, because the strings
// of JNI use a different encoding.
#include <jni.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <mutex>
#include <string>
#include <vector>

#include "imdk/geo.h"
#include "imdk/lan_link.h"
#include "imdk/muni.h"
#include "imdk/nmea.h"
#include "imdk/operating_place.h"
#include "imdk/parks.h"
#include "imdk/spot_files.h"
#include "imdk/spots.h"

namespace {

struct Data {
    imdk::MemorySource muni_src{nullptr, 0}, park_src{nullptr, 0};
    imdk::MemorySource base_src{nullptr, 0};  // spots.bin of the APK
    std::string all_spots;                    // with the downloaded lists in it
    imdk::MemorySource spot_src{nullptr, 0};
    imdk::MuniData muni;
    imdk::SpotData spots;
    imdk::ParkData parks;
    imdk::OperatingPlace place;  // of the last look_up()
    imdk::NmeaParser nmea;
};

std::mutex g_data_mutex, g_lan_mutex;
Data g_data;
imdk::LanSender g_lan;

void random_bytes(uint8_t* p, size_t n) {
    std::FILE* f = std::fopen("/dev/urandom", "rb");
    // Going on with predictable numbers would be worse than ending here.
    if (!f || std::fread(p, 1, n, f) != n) std::abort();
    std::fclose(f);
}

std::string from_java(JNIEnv* env, jbyteArray a) {
    if (!a) return {};
    std::string s(static_cast<size_t>(env->GetArrayLength(a)), '\0');
    if (!s.empty()) env->GetByteArrayRegion(a, 0, static_cast<jsize>(s.size()), reinterpret_cast<jbyte*>(&s[0]));
    return s;
}

jbyteArray to_java(JNIEnv* env, const std::string& s) {
    const jbyteArray a = env->NewByteArray(static_cast<jsize>(s.size()));
    if (a && !s.empty()) env->SetByteArrayRegion(a, 0, static_cast<jsize>(s.size()), reinterpret_cast<const jbyte*>(s.data()));
    return a;
}

bool set_source(JNIEnv* env, jobject buffer, imdk::MemorySource& src) {
    void* p = buffer ? env->GetDirectBufferAddress(buffer) : nullptr;
    if (!p) return false;
    src = imdk::MemorySource(p, static_cast<uint32_t>(env->GetDirectBufferCapacity(buffer)));
    return true;
}

// Lines of fields separated by tabs, the first one being the kind of the line.
void add_line(std::string& out, const std::vector<std::string>& fields) {
    for (size_t i = 0; i < fields.size(); ++i) {
        if (i) out += '\t';
        for (char c : fields[i]) out += static_cast<unsigned char>(c) < 32 ? ' ' : c;
    }
    out += '\n';
}

void add_spot(std::string& out, const char* kind, const imdk::Spot& s) {
    const auto flag = [](bool b) { return std::string(b ? "1" : "0"); };
    add_line(out, {kind, s.type == imdk::kSota ? "SOTA" : "POTA", s.ref, s.name,
                   s.alt_m == imdk::kAltUnknown ? "" : std::to_string(s.alt_m), std::to_string(s.points),
                   std::to_string(static_cast<int>(s.bearing_deg + 0.5) % 360), imdk::compass_ja(s.bearing_deg),
                   std::to_string(std::lround(s.distance_m)), flag(s.has_area), flag(s.inside), flag(s.area_changed)});
}

}  // namespace

#define CORE(type, name) extern "C" JNIEXPORT type JNICALL Java_jp_nao700_imadoko_Core_##name

// The buffers must stay as they are from now on. The result has a bit for each file that can be used.
CORE(jint, open)(JNIEnv* env, jobject, jobject muni, jobject spots, jobject parks) {
    std::lock_guard<std::mutex> lock(g_data_mutex);
    Data& d = g_data;
    int ok = 0;
    if (set_source(env, muni, d.muni_src) && d.muni.open(d.muni_src)) ok |= 1;
    if (set_source(env, spots, d.base_src) && d.spots.open(d.base_src)) ok |= 2;
    if (set_source(env, parks, d.park_src) && d.parks.open(d.park_src)) ok |= 4;
    return ok;
}

// Puts the downloaded lists in the place of those in the APK; null for none.
// The result has a bit for each kind there is now: 1 for POTA, 2 for SOTA.
CORE(jint, setLists)(JNIEnv* env, jobject, jbyteArray pota, jbyteArray sota) {
    std::lock_guard<std::mutex> lock(g_data_mutex);
    Data& d = g_data;
    const std::string p = from_java(env, pota), s = from_java(env, sota);
    imdk::MemorySource p_src(p.data(), static_cast<uint32_t>(p.size())), s_src(s.data(), static_cast<uint32_t>(s.size()));
    d.all_spots = imdk::merge_spots(&d.base_src, &p_src, &s_src);
    d.spot_src = imdk::MemorySource(d.all_spots.data(), static_cast<uint32_t>(d.all_spots.size()));
    d.spots.open(d.spot_src);
    return (imdk::count_spots(d.spot_src, imdk::kPota) ? 1 : 0) | (imdk::count_spots(d.spot_src, imdk::kSota) ? 2 : 0);
}

// Converts a downloaded list. today: like 20261223. Empty when it is not such a list.
CORE(jbyteArray, convertList)(JNIEnv* env, jobject, jbyteArray csv_path, jboolean sota, jint today) {
    std::string csv;
    if (std::FILE* f = std::fopen(from_java(env, csv_path).c_str(), "rb")) {
        char part[65536];
        for (size_t n; (n = std::fread(part, 1, sizeof part, f)) > 0;) csv.append(part, n);
        std::fclose(f);
    }
    return to_java(env, imdk::spots_from_csv(csv, sota ? imdk::kSota : imdk::kPota, today));
}

CORE(jbyteArray, lookUpLines)(JNIEnv* env, jobject, jdouble lat, jdouble lon, jdouble radius_m, jboolean pota, jboolean sota) {
    std::lock_guard<std::mutex> lock(g_data_mutex);
    Data& d = g_data;
    imdk::OperatingPlace& p = d.place;
    p.fix = imdk::Fix{};
    p.fix.valid = true;
    p.fix.lat = lat;
    p.fix.lon = lon;
    p.has_municipality = d.muni.is_open() && d.muni.locate(lat, lon, p.municipality);
    p.pota.clear();
    p.sota.clear();
    std::string out;
    add_line(out, {"GRID", imdk::grid_square(lat, lon)});
    if (p.has_municipality) {
        const imdk::Municipality& m = p.municipality;
        add_line(out, {"MUNI", m.pref + m.name, m.number,
                       m.kind == imdk::NumberKind::Jcc ? "JCC" : m.kind == imdk::NumberKind::Jcg ? "JCG" : "",
                       m.exact ? "1" : "0"});
    }
    if (d.spots.is_open()) {
        p.pota = imdk::parks_here(d.spots, d.parks, lat, lon);
        p.sota = d.spots.nearby(lat, lon, imdk::kSotaHereM, 1, imdk::kSotaMask);
        for (const imdk::Spot& s : p.pota) add_spot(out, "HERE", s);
        for (const imdk::Spot& s : p.sota) add_spot(out, "HERE", s);
        const unsigned mask = (pota ? imdk::kPotaMask : 0) | (sota ? imdk::kSotaMask : 0);
        for (const imdk::Spot& s : imdk::around(d.spots, d.parks, lat, lon, radius_m, SIZE_MAX, mask)) add_spot(out, "NEAR", s);
    }
    return to_java(env, out);
}

// The message about the place of the last lookUpLines(). utc_s: time of the position, 0 for none.
CORE(jbyteArray, placeMessage)(JNIEnv* env, jobject, jint state, jlong utc_s) {
    std::lock_guard<std::mutex> lock(g_data_mutex);
    imdk::OperatingPlace& p = g_data.place;
    switch (state) {
        case 0: p.state = imdk::PlaceState::Live; break;
        case 1: p.state = imdk::PlaceState::Last; break;
        case 2: p.state = imdk::PlaceState::Wait; break;
        default: p.state = imdk::PlaceState::Off; break;
    }
    const std::time_t t = static_cast<std::time_t>(utc_s);
    std::tm tm = {};
    const bool timed = utc_s > 0 && gmtime_r(&t, &tm);
    imdk::Fix& f = p.fix;
    f.has_time = f.has_date = timed;
    f.year = tm.tm_year + 1900;
    f.month = tm.tm_mon + 1;
    f.day = tm.tm_mday;
    f.hour = tm.tm_hour;
    f.minute = tm.tm_min;
    f.second = tm.tm_sec;
    return to_java(env, imdk::place_message(p, APP_VERSION, timed));
}

// Android gives the height above the ellipsoid; the one above the sea is in the NMEA sentences.
CORE(jdouble, nmeaAltitude)(JNIEnv* env, jobject, jbyteArray sentence) {
    std::lock_guard<std::mutex> lock(g_data_mutex);
    const std::string s = from_java(env, sentence);
    double altitude = std::nan("");
    // Not every phone ends its sentences with a line break.
    for (char c : s + "\r\n") {
        if (g_data.nmea.feed(c) != imdk::NmeaParser::Event::Fix) continue;
        const imdk::Fix& f = g_data.nmea.fix();
        if (f.valid && f.has_alt) altitude = f.alt_m;
    }
    return altitude;
}

CORE(jbyteArray, normalizeLanCode)(JNIEnv* env, jobject, jbyteArray typed) {
    return to_java(env, imdk::normalize_lan_code(from_java(env, typed)));
}

CORE(jbyteArray, makeLanDevice)(JNIEnv* env, jobject) { return to_java(env, imdk::make_lan_device(random_bytes)); }

CORE(jboolean, lanStart)(JNIEnv* env, jobject, jbyteArray code, jbyteArray device, jbyteArray name) {
    std::lock_guard<std::mutex> lock(g_lan_mutex);
    g_lan = imdk::LanSender();
    return g_lan.start(from_java(env, code), from_java(env, device), from_java(env, name), random_bytes);
}

CORE(void, lanStop)(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lock(g_lan_mutex);
    g_lan.stop();
}

CORE(void, lanSetMessage)(JNIEnv* env, jobject, jbyteArray message, jbyteArray same) {
    std::lock_guard<std::mutex> lock(g_lan_mutex);
    g_lan.set_message(from_java(env, message), from_java(env, same));
}

// 'S' (search: to everyone) or 'P' (to the receiver) and the datagram; null when none is due.
CORE(jbyteArray, lanPoll)(JNIEnv* env, jobject, jlong now_ms) {
    std::lock_guard<std::mutex> lock(g_lan_mutex);
    imdk::LanSender::Datagram d;
    if (!g_lan.poll(static_cast<uint64_t>(now_ms), d)) return nullptr;
    return to_java(env, (d.search ? "S" : "P") + d.data);
}

CORE(jboolean, lanReceive)(JNIEnv* env, jobject, jbyteArray datagram) {
    std::lock_guard<std::mutex> lock(g_lan_mutex);
    return g_lan.receive(from_java(env, datagram));
}

CORE(jbyteArray, lanLast)(JNIEnv* env, jobject, jbyteArray message) {
    std::lock_guard<std::mutex> lock(g_lan_mutex);
    return to_java(env, g_lan.last_datagram(from_java(env, message)));
}

// 0: stopped, 1: searching, 2: connected, 3: connected and the messages arrive.
CORE(jint, lanState)(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lock(g_lan_mutex);
    switch (g_lan.state()) {
        case imdk::LanSender::State::Stopped: return 0;
        case imdk::LanSender::State::Searching: return 1;
        case imdk::LanSender::State::Connected: break;
    }
    return g_lan.delivered() ? 3 : 2;
}

CORE(jbyteArray, lanReceiverName)(JNIEnv* env, jobject) {
    std::lock_guard<std::mutex> lock(g_lan_mutex);
    return to_java(env, g_lan.receiver_name());
}
