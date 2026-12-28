// いまどこロケーター for the M5Stack Cardputer ADV and Cardputer.
//
// Three tasks: the receiver (receiver.cpp), the look-up of places on the SD
// card, and the screen, keys and sound in loop().
#include <M5Cardputer.h>
#include <Preferences.h>
#include <SD.h>
#include <SPI.h>
#include <dirent.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "imdk/geo.h"
#include "model.h"
#include "places.h"
#include "receiver.h"
#include "sound.h"
#include "ui.h"

SET_LOOP_TASK_STACK_SIZE(16 * 1024);

namespace {

constexpr int kSdSck = 40, kSdMiso = 39, kSdMosi = 14, kSdCs = 12;
constexpr int kLoraCs = 5;  // on the Cap; shares the bus with the card
constexpr const char* kFolder = "/sd/imadoko";
constexpr double kMovedM = 10;
constexpr uint32_t kLookUpMs = 10000;  // looked up again at least this often while there is a position

// Without a parent: M5Cardputer may not be constructed yet when this is, and the
// address of its display would be null then.
M5Canvas canvas;
Receiver receiver;
SoundOutput sound;
bool adv = false;  // Cardputer ADV, not the older model
Ui ui;
Model model;
Preferences saved;

// Between loop() and the look-up task.
std::mutex shared;
struct {
    bool wanted = false;
    imdk::Fix fix;
    bool replayed = false;
    Query query;
    bool done = false;
    Place place;
    bool place_replayed = false;
    CardInfo card;
} job;

CardInfo mount(std::unique_ptr<Places>& places) {
    places.reset();  // closes the files
    SD.end();
    CardInfo c;
    if (!SD.begin(kSdCs, SPI, 20000000, "/sd", 8)) return c;
    places.reset(new Places);
    c.mounted = places->open(kFolder);
    c.muni = places->has_muni();
    c.parks = places->has_parks();
    c.pota = places->has_pota_list();
    c.sota = places->sota_count();
    return c;
}

// True while the card answers. Reads past every cache.
bool card_present() {
    static uint8_t sector[512];
    return SD.sectorSize() == sizeof sector && SD.readRAW(sector, 0);
}

[[noreturn]] void look_up_task(void*) {
    std::unique_ptr<Places> places;
    bool mounted = false;
    uint32_t checked = 0;
    for (;;) {
        const uint32_t now = millis();
        if (!checked || now - checked > 3000) {  // the card can be changed at any time
            if (!mounted || !card_present()) {
                const CardInfo c = mount(places);
                mounted = c.mounted;
                std::lock_guard<std::mutex> lock(shared);
                job.card = c;
            }
            checked = millis() | 1;
        }
        bool go = false;
        imdk::Fix fix;
        Query query;
        bool replayed = false;
        {
            std::lock_guard<std::mutex> lock(shared);
            if (job.wanted && mounted) {
                go = true;
                job.wanted = false;
                fix = job.fix;
                query = job.query;
                replayed = job.replayed;
            }
        }
        if (go) {
            const uint32_t start = millis();
            Place p = places->look_up(fix, query);
            log_i("looked up in %u ms, stack left %u, heap %u (least %u)", static_cast<unsigned>(millis() - start),
                  static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)), static_cast<unsigned>(ESP.getFreeHeap()),
                  static_cast<unsigned>(ESP.getMinFreeHeap()));
            std::lock_guard<std::mutex> lock(shared);
            job.place = std::move(p);
            job.place_replayed = replayed;
            job.done = true;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

// Asks for a look-up when the position or the settings changed.
void request_look_up() {
    static imdk::Fix asked;
    static Query asked_query;
    static bool any = false, asked_replayed = false;
    static uint32_t asked_ms = 0;
    const bool replayed = model.link.state == LinkInfo::State::Replaying;
    imdk::Fix fix = model.link.fix;
    if (!fix.valid || !model.link.had_fix || model.now - model.link.fix_ms > 5000) {
        // Without a position only the settings can change the answer.
        if (!any || !model.place.known || model.settings.query == asked_query) return;
        fix = model.place.fix;
        if (model.place_replayed != replayed) return;
    } else if (any && model.settings.query == asked_query && replayed == asked_replayed &&
               model.now - asked_ms < kLookUpMs &&
               imdk::distance_m(asked.lat, asked.lon, fix.lat, fix.lon) < kMovedM) {
        return;
    }
    any = true;
    asked = fix;
    asked_query = model.settings.query;
    asked_replayed = replayed;
    asked_ms = model.now;
    std::lock_guard<std::mutex> lock(shared);
    job.wanted = true;
    job.fix = fix;
    job.query = asked_query;
    job.replayed = replayed;
}

void take_place() {
    static double saved_lat = 0, saved_lon = 0;
    {
        std::lock_guard<std::mutex> lock(shared);
        model.card = job.card;
        if (!job.done) return;
        job.done = false;
        // The user may have started or ended a recording since.
        if (job.place_replayed != (model.link.state == LinkInfo::State::Replaying)) return;
        model.place = std::move(job.place);
        model.place_replayed = job.place_replayed;
    }
    const Place& p = model.place;
    const uint32_t code = p.has_municipality ? p.municipality.code : 0;
    model.alerts.set_place(code, p.fix.lat, p.fix.lon);
    // Disaster reports can arrive before the first position of the next time.
    if (!model.place_replayed && imdk::distance_m(saved_lat, saved_lon, p.fix.lat, p.fix.lon) > 2000) {
        saved_lat = p.fix.lat;
        saved_lon = p.fix.lon;
        saved.putDouble("lat", saved_lat);
        saved.putDouble("lon", saved_lon);
        saved.putUInt("code", code);
    }
}

void restore_alert_place() {
    model.alerts.clear();
    if (saved.isKey("lat"))
        model.alerts.set_place(saved.getUInt("code", 0), saved.getDouble("lat", 0), saved.getDouble("lon", 0));
}

void apply_settings() {
    static const uint8_t kLight[] = {30, 80, 150, 255};
    M5Cardputer.Display.setBrightness(kLight[model.settings.brightness & 3]);
    sound.set_volume(model.settings.volume);
}

void load_settings() {
    Settings& s = model.settings;
    s.query.radius_km = std::max(1, std::min(100, static_cast<int>(saved.getInt("radius", s.query.radius_km))));
    s.query.pota = saved.getBool("pota", s.query.pota);
    s.query.sota = saved.getBool("sota", s.query.sota);
    s.brightness = saved.getInt("bright", s.brightness) & 3;
    s.volume = saved.getInt("volume", s.volume) & 3;
    s.light = saved.getBool("light", s.light);
    s.everywhere = saved.getBool("everywhere", s.everywhere);
}

void save_settings() {  // only what changed is written to the flash
    const Settings& s = model.settings;
    if (saved.getInt("radius", -1) != s.query.radius_km) saved.putInt("radius", s.query.radius_km);
    if (saved.getBool("pota", true) != s.query.pota) saved.putBool("pota", s.query.pota);
    if (saved.getBool("sota", true) != s.query.sota) saved.putBool("sota", s.query.sota);
    if (saved.getInt("bright", -1) != s.brightness) saved.putInt("bright", s.brightness);
    if (saved.getInt("volume", -1) != s.volume) saved.putInt("volume", s.volume);
    if (saved.getBool("light", false) != s.light) saved.putBool("light", s.light);
    if (saved.getBool("everywhere", false) != s.everywhere) saved.putBool("everywhere", s.everywhere);
}

// Beeps that wait for the screen to show what they are about.
int beeps_wanted = 0;
std::vector<Point2D_t> keys_before;  // the keys that read_keys() has seen held down

// Two tones in turn. Stops at a key when `may_stop`; that key still counts.
void beep(int count, bool may_stop, const std::function<void(int)>& during = nullptr) {
    bool released = M5Cardputer.Keyboard.keyList().empty();
    for (int n = 0; n < count; ++n) {
        sound.tone(n % 2 ? 2600 : 1900, 250);
        if (during) during(n);
        const uint32_t start = millis();
        while (sound.playing() && millis() - start < 1000) {
            delay(5);
            if (!may_stop) continue;
            M5Cardputer.update();
            const bool none = M5Cardputer.Keyboard.keyList().empty();
            if (released && !none) return;
            released |= none;
            if (none) keys_before.clear();  // the same key can be pressed again
        }
    }
}

// On a real Cardputer ADV an output that was started at power-on stayed silent later, while one started right before
// the sound was heard (the sound test). So it is started anew for every report.
void play_beeps() {
    const int count = beeps_wanted;
    beeps_wanted = 0;
    if (!count || !model.settings.volume) return;
    model.sound_ok = sound.begin(adv, saved.getInt("sound", 1));
    sound.set_volume(model.settings.volume);
    beep(count, true);
}

// Plays every way of driving the speaker at full volume. The number of the one that was heard is kept.
void test_sound() {
    auto& g = M5Cardputer.Display;
    const auto page = [&](int color, const std::vector<std::string>& lines) {
        g.fillScreen(TFT_BLACK);
        g.setFont(&fonts::efontJA_12);
        g.setTextColor(color, TFT_BLACK);
        for (size_t i = 0; i < lines.size(); ++i) g.drawString(lines[i].c_str(), 4, 4 + static_cast<int>(i) * 16);
    };
    const int way = saved.getInt("sound", 1);
    std::vector<std::string> results;
    sound.set_volume(3);
    for (int i = 1; i <= SoundOutput::kWays; ++i) {
        std::vector<std::string> lines = {"音のテスト　" + std::to_string(i) + " 番を鳴らしています"};
        lines.insert(lines.end(), results.begin(), results.end());
        page(TFT_WHITE, lines);
        const bool ok = sound.begin(adv, i);
        std::string measured;
        beep(6, false, [&](int n) {
            if (n == 1) measured = sound.measure();
        });
        results.push_back(std::to_string(i) + (ok ? " ○ " : " × ") + measured);
        delay(700);
    }
    std::vector<std::string> lines = {"聞こえた番号を押してください（1〜3）", "0：どれも聞こえない", ""};
    lines.insert(lines.end(), results.begin(), results.end());
    page(TFT_WHITE, lines);
    int chosen = -1;
    while (chosen < 0) {
        M5Cardputer.update();
        for (const Point2D_t& k : M5Cardputer.Keyboard.keyList()) {
            const char c = M5Cardputer.Keyboard.getKeyValue(k).value_first;
            if (c >= '0' && c <= '0' + SoundOutput::kWays) chosen = c - '0';
        }
        delay(10);
    }
    if (chosen) saved.putInt("sound", chosen);
    model.sound_ok = sound.begin(adv, chosen ? chosen : way);
    apply_settings();
}

// The recordings on the card, one after the other, then the receiver again.
void next_recording() {
    std::vector<std::string> files;
    if (DIR* d = opendir(kFolder)) {
        while (const dirent* e = readdir(d)) {
            const std::string name = e->d_name;
            if (name.size() > 5 && name[0] != '.' && name.compare(name.size() - 5, 5, ".nmea") == 0) files.push_back(name);
        }
        closedir(d);
    }
    std::sort(files.begin(), files.end());
    static std::string playing;
    const auto next = playing.empty() ? files.begin() : std::upper_bound(files.begin(), files.end(), playing);
    if (playing.empty() && files.empty()) return;
    playing = next == files.end() ? "" : *next;
    receiver.replay(playing.empty() ? "" : std::string(kFolder) + "/" + playing);
    // Nothing of a recording may look like a real place or report, or the other way round.
    model.place = Place();
    restore_alert_place();
}

void press(char c) {
    const int volume = model.settings.volume;
    beeps_wanted = 0;
    switch (ui.key(c, model)) {
        case Ui::Action::Settings:
            apply_settings();
            save_settings();
            if (volume != model.settings.volume && model.settings.volume) beeps_wanted = 2;
            break;
        case Ui::Action::SoundTest: test_sound(); break;
        case Ui::Action::Replay: next_recording(); break;
        case Ui::Action::None: break;
    }
}

// True when a key was pressed. Holding an arrow repeats it.
bool read_keys() {
    std::vector<Point2D_t>& before = keys_before;
    static char held = 0;
    static uint32_t repeat_at = 0;
    const std::vector<Point2D_t> now = M5Cardputer.Keyboard.keyList();
    bool any = false;
    for (const Point2D_t& k : now) {
        if (std::find(before.begin(), before.end(), k) != before.end()) continue;
        const uint8_t value = static_cast<uint8_t>(M5Cardputer.Keyboard.getKeyValue(k).value_first);
        char c = static_cast<char>(value);
        if (value == KEY_ENTER) c = Ui::Enter;
        else if (value == KEY_TAB) c = Ui::Tab;
        else if (value == KEY_BACKSPACE) c = Ui::Back;
        else if (value < 0x20 || value > 0x7E) continue;  // shift, fn and the like
        press(c);
        any = true;
        held = c == Ui::Up || c == Ui::Down ? c : 0;
        repeat_at = millis() + 400;
    }
    if (now.empty()) held = 0;
    if (held && static_cast<int32_t>(millis() - repeat_at) >= 0) {
        press(held);
        any = true;
        repeat_at = millis() + 120;
    }
    before = now;
    if (M5Cardputer.BtnA.wasPressed()) {
        press(Ui::Tab);
        any = true;
    }
    return any;
}

}  // namespace

void setup() {
    auto config = M5.config();
    config.internal_mic = false;
    M5Cardputer.begin(config, true);
    Serial.begin(115200);
    // Upright with the keyboard below. From M5GFX 0.3 on this is 0; it was 1 before, as in the examples of M5Cardputer.
    M5Cardputer.Display.setRotation(0);
    adv = M5.getBoard() == m5::board_t::board_M5CardputerADV;
    if (adv) {  // these pins belong to the keyboard on the older model
        pinMode(kLoraCs, OUTPUT);
        digitalWrite(kLoraCs, HIGH);
    }
    SPI.begin(kSdSck, kSdMiso, kSdMosi, kSdCs);
    canvas.setColorDepth(16);
    if (!canvas.createSprite(240, 135)) log_e("no memory for the screen");

    saved.begin("imadoko", false);
    load_settings();
    model.sound_ok = sound.begin(adv, saved.getInt("sound", 1));
    apply_settings();
    restore_alert_place();
    receiver.begin(adv);
    xTaskCreatePinnedToCore(look_up_task, "places", 12288, nullptr, 1, nullptr, 0);
}

void loop() {
    static uint32_t drawn = 0, battery_at = 0;
    M5Cardputer.update();
    model.now = millis();
    model.link = receiver.info();
    bool draw = read_keys();
    // A key can have changed the source.
    model.link = receiver.info();
    for (const Receiver::Report& r : receiver.take_reports()) draw |= model.alerts.add(r.report, r.time, model.now);
    model.alerts.expire(model.now);
    take_place();
    request_look_up();
    if (const Alert* a = model.alerts.take_news(model.settings.everywhere)) {
        ui.show_alert(*a);
        beeps_wanted = a->report.level == imdk::AlertLevel::Emergency ? 12 : 4;
        draw = true;
    }
    if (!battery_at || model.now - battery_at > 10000) {
        battery_at = model.now | 1;
        model.battery = M5Cardputer.Power.getBatteryLevel();
    }
    if (draw || model.now - drawn >= 500) {
        drawn = model.now;
        ui.draw(canvas, model);
        canvas.pushSprite(&M5Cardputer.Display, 0, 0);
    }
    play_beeps();
    delay(5);
}
