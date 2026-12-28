// Runs the screens of the Cardputer version on a PC: plays an NMEA recording
// through the same parser, look-up and pages, and saves what they show.
//
//   ui_shots DATA_FOLDER RECORDING.nmea OUT_FOLDER [SECONDS]
//
// Exits with 1 when the recording gives no position or no municipality.
#include <M5GFX.h>

#include <cstdio>
#include <fstream>
#include <string>

#include "imdk/l1s.h"
#include "imdk/nmea.h"
#include "model.h"
#include "ui.h"

namespace {

M5Canvas canvas;
std::string out;

void save(Ui& ui, const Model& m, const std::string& name) {
    ui.draw(canvas, m);
    std::ofstream f(out + "/" + name + ".ppm", std::ios::binary);
    f << "P6\n" << canvas.width() << " " << canvas.height() << "\n255\n";
    for (int y = 0; y < canvas.height(); ++y)
        for (int x = 0; x < canvas.width(); ++x) {
            const lgfx::rgb888_t c(canvas.color16to24(canvas.readPixel(x, y)));
            const char rgb[] = {static_cast<char>(c.r), static_cast<char>(c.g), static_cast<char>(c.b)};
            f.write(rgb, 3);
        }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    out = argv[3];
    const int seconds = argc > 4 ? std::atoi(argv[4]) : 1 << 30;
    canvas.setColorDepth(16);
    if (!canvas.createSprite(240, 135)) return 2;

    Model m;
    Ui ui;
    save(ui, m, "no-card");
    Places places;
    m.card.mounted = places.open(argv[1]);
    m.card.muni = places.has_muni();
    m.card.parks = places.has_parks();
    m.card.pota = places.has_pota_list();
    m.card.sota = places.sota_count();
    m.battery = 80;
    save(ui, m, "waiting");

    m.link.state = LinkInfo::State::Replaying;
    m.link.port = "recording";
    std::ifstream f(argv[2], std::ios::binary);
    imdk::NmeaParser parser;
    imdk::L1sDecoder decoder;
    int last = -1, played = 0;
    for (char c; played <= seconds && f.get(c);) {
        const imdk::NmeaParser::Event e = parser.feed(c);
        if (e == imdk::NmeaParser::Event::L1s) {
            const imdk::Fix& x = parser.fix();
            imdk::L1sReport r;
            m.link.had_l1s = true;
            m.link.l1s_ms = m.now;
            if (parser.l1s().crc_ok() && decoder.decode(parser.l1s(), {x.year, x.month, x.day, x.hour, x.minute}, r))
                m.alerts.add(r, japan_time(x), m.now);
        }
        if (e != imdk::NmeaParser::Event::Fix) continue;
        m.link.fix = parser.fix();
        if (m.link.fix.second != last) {
            last = m.link.fix.second;
            m.now += 1000;
            ++played;
        }
        if (!m.link.fix.valid) continue;
        m.link.had_fix = true;
        m.link.fix_ms = m.now;
    }
    if (!m.link.had_fix) return 1;
    m.place = places.look_up(m.link.fix, m.settings.query);
    m.place_replayed = true;
    if (!m.place.has_municipality) return 1;
    m.alerts.set_place(m.place.municipality.code, m.place.fix.lat, m.place.fix.lon);
    std::printf("%s%s %s, %zu parks, %zu summits, %zu around, %zu reports\n", m.place.municipality.pref.c_str(),
                m.place.municipality.name.c_str(), m.place.municipality.number.c_str(), m.place.pota.size(),
                m.place.sota.size(), m.place.around.size(), m.alerts.all().size());

    save(ui, m, "place");
    ui.key('2', m);
    save(ui, m, "around");
    for (int i = 0; i < 100; ++i) ui.key(Ui::Down, m);  // past the end
    save(ui, m, "around-end");
    ui.key(Ui::Enter, m);
    save(ui, m, "around-detail");
    ui.key(Ui::Back, m);
    ui.key('3', m);
    save(ui, m, "alerts");
    ui.key(Ui::Enter, m);
    save(ui, m, "alert-detail");
    ui.key(Ui::Back, m);
    if (const Alert* a = m.alerts.take_news(true)) {
        ui.show_alert(*a);
        save(ui, m, "alert-news");
        ui.key(Ui::Enter, m);
    }
    ui.key('4', m);
    save(ui, m, "receiver");
    LinkInfo link = m.link;
    m.link.had_l1s = false;
    m.link.l1s_old_chip = true;
    m.link.chip = "V6.3.2.0";
    save(ui, m, "receiver-old");
    ui.key('3', m);
    save(ui, m, "alerts-old");
    ui.key('4', m);
    m.link = link;
    ui.key('h', m);
    save(ui, m, "help");
    for (int i = 0; i < 100; ++i) {
        ui.key(Ui::Down, m);
        ui.draw(canvas, m);
    }
    save(ui, m, "help-end");
    ui.key(Ui::Back, m);
    ui.key(Ui::Back, m);
    ui.key('c', m);
    save(ui, m, "place-light");
    m.now += 60000;
    save(ui, m, "place-last");
    return 0;
}
