#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <iterator>

#include "imdk/geo.h"
#include "imdk/operating_place.h"

using imdk::Spot;
using lgfx::LovyanGFX;

namespace {

constexpr int kWidth = 240, kHeight = 135, kTop = 17;
constexpr int kRowHeight = 29, kRows = 4;
constexpr int kLineHeight = 17, kLines = 6;
constexpr uint32_t kL1sMs = 60000;  // L1S messages arrive every few seconds while the satellite is in view
constexpr int kRadii[] = {5, 10, 20, 50};

// These fonts have every character of the place names in Japan; those of the lgfxJapan family do not.
const lgfx::IFont* const kSmall = &fonts::efontJA_12;
const lgfx::IFont* const kMiddle = &fonts::efontJA_16;
const lgfx::IFont* const kBig = &fonts::efontJA_24;

const char* const kHelp =
    "1〜4、Tab：画面の切り替え\n"
    "↑↓：選ぶ　←→：画面の切り替え\n"
    "Enter：詳しく見る　`：戻る\n"
    "R：周辺の範囲（5・10・20・50 km）\n"
    "P / S：POTA / SOTA を一覧に出す\n"
    "B：明るさ　C：白黒の反転\n"
    "V：通知の音量\n"
    "T：音のテスト\n"
    "E：対象外の災危通報も通知する\n"
    "D：SD カードの記録を再生する\n"
    "\n"
    "方位は真北が基準です。\n"
    "POTA と SOTA の「いまここ」は推定です。運用の前に、範囲を確かめてください。\n"
    "避難の判断を、この機器だけに頼らないでください。\n";

std::string format(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string format(const char* f, ...) {
    char b[96];
    va_list a;
    va_start(a, f);
    std::vsnprintf(b, sizeof b, f, a);
    va_end(a);
    return b;
}

size_t char_size(char c) {
    const unsigned char u = static_cast<unsigned char>(c);
    return u < 0x80 ? 1 : u < 0xE0 ? 2 : u < 0xF0 ? 3 : 4;
}

// The bytes at the start of s, up to the end of a line, that fit in the width.
size_t fitting(LovyanGFX& g, const std::string& s, size_t from, int width) {
    size_t at = from;
    for (int used = 0; at < s.size() && s[at] != '\n';) {
        const std::string c = s.substr(at, char_size(s[at]));
        used += g.textWidth(c.c_str());
        if (used > width) break;
        at += c.size();
    }
    return at - from;
}

int text(LovyanGFX& g, const lgfx::IFont* font, uint32_t color, int x, int y, const std::string& s, int width = kWidth) {
    g.setFont(font);
    g.setTextColor(color);
    std::string shown = s;
    if (fitting(g, s, 0, width) < s.size()) shown = s.substr(0, fitting(g, s, 0, width - g.textWidth("…"))) + "…";
    return g.drawString(shown.c_str(), x, y);
}

void text_right(LovyanGFX& g, const lgfx::IFont* font, uint32_t color, int right, int y, const std::string& s) {
    g.setFont(font);
    g.setTextColor(color);
    g.drawString(s.c_str(), right - g.textWidth(s.c_str()), y);
}

std::string distance(const Spot& s) {
    if (s.inside) return "区域内";
    if (s.distance_m < 1000) return format("%.0f m", s.distance_m);
    return format(s.distance_m < 99950 ? "%.1f km" : "%.0f km", s.distance_m / 1000);
}

int whole_degrees(const Spot& s) { return static_cast<int>(s.bearing_deg + 0.5) % 360; }

std::string position(double lat, double lon) {
    return format("%c%.5f %c%.5f", lat < 0 ? 'S' : 'N', std::fabs(lat), lon < 0 ? 'W' : 'E', std::fabs(lon));
}

void arrow(LovyanGFX& g, uint32_t color, int x, int y, double bearing) {
    const auto at = [&](double turn, double r, int& px, int& py) {
        const double a = (bearing + turn) * imdk::kPi / 180;
        px = x + static_cast<int>(std::lround(r * std::sin(a)));
        py = y - static_cast<int>(std::lround(r * std::cos(a)));
    };
    int ax, ay, bx, by, cx, cy;
    at(0, 7, ax, ay);
    at(145, 7, bx, by);
    at(215, 7, cx, cy);
    g.fillTriangle(ax, ay, bx, by, x, y, color);
    g.fillTriangle(ax, ay, cx, cy, x, y, color);
}

std::string spot_text(const Spot& s) {
    std::string t = s.name + "\n";
    if (!s.inside) t += std::string(imdk::compass_ja(s.bearing_deg)) + format("（%d°）へ ", whole_degrees(s));
    t += distance(s) + "\n";
    if (s.type == imdk::kSota) {
        if (s.alt_m != imdk::kAltUnknown) t += format("標高 %d m　", s.alt_m);
        t += format("%d 点\n", s.points);
    }
    if (!s.area.empty()) t += "地域 " + s.area + "\n";
    if (s.has_area) {
        t += s.inside ? "区域の中にいます（2010 年度の区域）\n" : "区域のいちばん近い端までの距離です\n";
        if (s.area_changed) t += "その後に区域が変わっています。要確認\n";
    }
    if (!s.inside) t += position(s.lat, s.lon) + "\n";
    return t;
}

std::string alert_text(const Alert& a) {
    std::string t = a.report.text;
    // The first line only repeats the title.
    const size_t line = t.find('\n');
    t.erase(0, line == std::string::npos ? t.size() : line + 1);
    const std::string match = match_label(a.match);
    std::string head = a.received.empty() ? "" : a.received;
    if (!match.empty()) head += (head.empty() ? "" : "　") + std::string("現在地は") + match;
    return head.empty() ? t : head + "\n" + t;
}

std::string alert_title(const Alert& a) { return std::string("【") + alert_label(a.report) + "】" + a.report.title; }

}  // namespace

std::string japan_time(const imdk::Fix& f) {
    if (!f.has_time) return {};
    int hour = f.hour + 9, day = f.day, month = f.month;
    if (hour >= 24) {
        hour -= 24;
        static const int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        if (f.has_date && month >= 1 && month <= 12) {
            const int leap = month == 2 && f.year % 4 == 0;  // right until 2099
            if (++day > kDays[month - 1] + leap) {
                day = 1;
                month = month % 12 + 1;
            }
        }
    }
    const std::string time = format("%02d:%02d", hour, f.minute);
    return f.has_date ? format("%d/%d ", month, day) + time : time;
}

const Ui::Palette& Ui::colors(const Model& m) const {
    static const Palette dark = {0x000000, 0xFFFFFF, 0xA8B4C4, 0x7C8696, 0x3A4454, 0x1F3A5C, 0x4CD07D, 0xFFB84D, 0xFF5C5C};
    static const Palette light = {0xFFFFFF, 0x000000, 0x404A58, 0x7C8696, 0xB8C0CC, 0xC8DCF8, 0x007A35, 0x9A5B00, 0xC81E1E};
    return m.settings.light ? light : dark;
}

int Ui::rows(const Model& m) const {
    if (page_ == kAround) return static_cast<int>(m.place.around.size());
    if (page_ == kAlerts) return static_cast<int>(m.alerts.all().size());
    return 0;
}

void Ui::read(const std::string& title, const std::string& text) {
    reader_.title = title;
    reader_.text = text;
    reader_.first = 0;
    reader_.more = false;
    reader_.level = -1;
}

void Ui::show_alert(const Alert& a) {
    read(alert_title(a), alert_text(a));
    reader_.level = static_cast<int>(a.report.level);
}

Ui::Action Ui::key(char c, Model& m) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    if (!reader_.title.empty()) {
        if (c == Up)
            reader_.first = std::max(0, reader_.first - 1);
        else if (c == Down)
            reader_.first += reader_.more;
        else
            reader_.title.clear();
        return Action::None;
    }
    const auto go = [&](int page) {
        page_ = (page + kPages) % kPages;
        selected_ = first_ = 0;
    };
    Settings& s = m.settings;
    switch (c) {
        case '1': case '2': case '3': case '4': go(c - '1'); break;
        case Tab: case Right: go(page_ + 1); break;
        case Left: go(page_ - 1); break;
        case Back: go(kPlace); break;
        case Up: selected_ = std::max(0, selected_ - 1); break;
        case Down: selected_ = std::max(0, std::min(rows(m) - 1, selected_ + 1)); break;
        case Enter:
            if (selected_ >= rows(m)) break;
            if (page_ == kAround) {
                const Spot& spot = m.place.around[static_cast<size_t>(selected_)];
                read(spot.ref, spot_text(spot));
            } else {
                const Alert& a = m.alerts.all()[static_cast<size_t>(selected_)];
                read(alert_title(a), alert_text(a));
            }
            break;
        case 'h': read("使い方", kHelp); break;
        case 'd': return Action::Replay;
        case 't': return Action::SoundTest;
        case 'r': {
            const int* next = std::upper_bound(std::begin(kRadii), std::end(kRadii), s.query.radius_km);
            s.query.radius_km = next == std::end(kRadii) ? kRadii[0] : *next;
            selected_ = first_ = 0;
            return Action::Settings;
        }
        case 'p': s.query.pota = !s.query.pota; selected_ = first_ = 0; return Action::Settings;
        case 's': s.query.sota = !s.query.sota; selected_ = first_ = 0; return Action::Settings;
        case 'b': s.brightness = (s.brightness + 1) % 4; return Action::Settings;
        case 'v': s.volume = (s.volume + 1) % 4; return Action::Settings;
        case 'c': s.light = !s.light; return Action::Settings;
        case 'e': s.everywhere = !s.everywhere; return Action::Settings;
        default: break;
    }
    return Action::None;
}

void Ui::draw(LovyanGFX& g, const Model& m) {
    g.fillScreen(colors(m).back);
    if (!reader_.title.empty()) {
        draw_reader(g, m);
        return;
    }
    // The lists change while the user looks at them.
    selected_ = std::max(0, std::min(selected_, rows(m) - 1));
    first_ = std::max(std::min(first_, selected_), selected_ - kRows + 1);
    header(g, m);
    switch (page_) {
        case kAround: draw_around(g, m); break;
        case kAlerts: draw_alerts(g, m); break;
        case kReceiver: draw_receiver(g, m); break;
        default: draw_place(g, m); break;
    }
}

void Ui::header(LovyanGFX& g, const Model& m) {
    const Palette& c = colors(m);
    using State = LinkInfo::State;
    const LinkInfo& l = m.link;
    uint32_t color = c.wait;
    std::string s;
    if (l.state == State::Searching) {
        s = "受信機を探しています";
    } else if (l.state == State::Silent) {
        s = "受信機が無応答";
        color = c.bad;
    } else {
        if (l.state == State::Replaying) s = "再生中 ";
        if (l.fix.valid && m.now - l.fix_ms < 5000) {
            s += "測位中";
            color = c.good;
        } else {
            s += l.had_fix ? "測位が途切れました" : "衛星を探しています";
        }
        if (l.fix.satellites >= 0) s += format(" %d", l.fix.satellites);
    }
    g.fillCircle(6, 8, 3, color);
    std::string right = japan_time(l.fix);
    right = right.size() > 5 ? right.substr(right.size() - 5) : right;
    if (m.battery >= 0) right += format("%s%d%%", right.empty() ? "" : " ", m.battery);
    g.setFont(kSmall);
    const int right_width = g.textWidth(right.c_str());
    text(g, kSmall, color, 13, 2, s, kWidth - 13 - right_width - 54);
    text_right(g, kSmall, c.sub, kWidth - 2, 2, right);
    for (int i = 0; i < kPages; ++i) {  // which of the pages this is
        const int x = kWidth - right_width - 48 + i * 10;
        if (i == page_)
            g.fillRect(x, 5, 7, 7, c.text);
        else
            g.drawRect(x, 5, 7, 7, c.dim);
    }
    g.drawFastHLine(0, kTop - 1, kWidth, c.line);
}

void Ui::draw_place(LovyanGFX& g, const Model& m) {
    const Palette& c = colors(m);
    if (!m.card.mounted) {
        text(g, kMiddle, c.bad, 6, 30, "SD カードを読めません");
        text(g, kSmall, c.sub, 6, 54, "カードの imadoko フォルダーに");
        text(g, kSmall, c.sub, 6, 70, "データファイルを入れて挿してください");
        text(g, kSmall, c.sub, 6, 94, "H：使い方");
        return;
    }
    if (!m.place.known) {
        text(g, kMiddle, c.text, 6, 30, "測位を待っています");
        text(g, kSmall, c.sub, 6, 54, "空の見える場所に置いてください");
        if (!m.card.muni) text(g, kSmall, c.bad, 6, 70, "muni.bin がなく、市区町村は出ません");
        text(g, kSmall, c.sub, 6, 94, "H：使い方　D：記録を再生");
        return;
    }
    const Place& p = m.place;
    const uint32_t ink = m.live() ? c.text : c.dim, sub = m.live() ? c.sub : c.dim;

    std::string name = m.card.muni ? "市区町村の外（海上など）" : "muni.bin がありません", above;
    std::string number = "-", kind = "JCC/JCG";
    if (p.has_municipality) {
        above = p.municipality.pref;
        if (!p.municipality.exact) above += "　境界付近の推定";
        name = p.municipality.name;
        number = p.municipality.number.empty() ? "なし" : p.municipality.number;
        if (p.municipality.kind == imdk::NumberKind::Jcc) kind = "JCC";
        if (p.municipality.kind == imdk::NumberKind::Jcg) kind = "JCG";
    }
    text(g, kSmall, sub, 4, 19, above, 160);
    if (!m.live()) text_right(g, kSmall, c.wait, kWidth - 4, 19, "最後の場所 " + japan_time(p.fix));
    g.setFont(kBig);
    const bool fits = g.textWidth(name.c_str()) <= kWidth - 8;
    text(g, fits ? kBig : kMiddle, ink, 4, fits ? 32 : 36, name, kWidth - 8);

    g.drawFastHLine(4, 59, kWidth - 8, c.line);
    int x = 4 + text(g, kSmall, sub, 4, 69, kind) + 5;
    text(g, kBig, ink, x, 60, number);
    const std::string grid = imdk::grid_square(p.fix.lat, p.fix.lon);
    text_right(g, kBig, ink, kWidth - 4, 60, grid);
    g.drawFastHLine(4, 86, kWidth - 8, c.line);

    const auto here = [&](int y, const char* label, const std::vector<Spot>& spots) {
        const int left = 4 + text(g, kSmall, sub, 4, y + 2, label) + 5;
        if (spots.empty()) {
            text(g, kMiddle, sub, left, y, "-");
            return;
        }
        std::string s = spots[0].ref;
        for (size_t i = 1; i < spots.size(); ++i) s += " " + spots[i].ref;
        if (spots.size() == 1) s += " " + spots[0].name;
        text(g, kMiddle, m.live() ? c.good : c.dim, left, y, s, kWidth - left - 4);
    };
    here(87, "POTA", p.pota);
    here(104, "SOTA", p.sota);
    std::string line = position(p.fix.lat, p.fix.lon);
    if (p.fix.has_alt) line += format(" %.0fm", p.fix.alt_m);
    text(g, kSmall, sub, 4, 121, line, kWidth - 8);
}

void Ui::draw_around(LovyanGFX& g, const Model& m) {
    const Palette& c = colors(m);
    const Query& q = m.settings.query;
    const std::string kinds = q.pota && q.sota ? "POTA・SOTA" : q.pota ? "POTA" : q.sota ? "SOTA" : "表示なし";
    if (m.place.around.empty()) {
        text(g, kMiddle, c.text, 6, 30, m.place.known ? "周辺にありません" : "測位を待っています");
        text(g, kSmall, c.sub, 6, 54, kinds + format("　%d km 以内", q.radius_km));
        text(g, kSmall, c.sub, 6, 70, "R：範囲　P：POTA　S：SOTA");
        if (q.pota && !m.card.pota) text(g, kSmall, c.wait, 6, 94, "公園のリスト（pota.bin）がありません");
        return;
    }
    const int count = rows(m);
    for (int i = 0; i < kRows && first_ + i < count; ++i) {
        const Spot& s = m.place.around[static_cast<size_t>(first_ + i)];
        const int y = kTop + 1 + i * kRowHeight;
        if (first_ + i == selected_) g.fillRect(0, y - 1, kWidth, kRowHeight, c.select);
        const uint32_t ink = m.live() ? c.text : c.dim;
        text(g, kMiddle, ink, 22, y - 1, s.ref);
        std::string right = distance(s);
        if (!s.inside) {
            arrow(g, s.type == imdk::kSota ? c.wait : c.good, 10, y + 13, s.bearing_deg);
            right = format("%d° ", whole_degrees(s)) + right;
        } else {
            g.fillCircle(10, y + 13, 5, c.good);
        }
        text_right(g, kMiddle, ink, kWidth - 8, y - 1, right);
        std::string name = s.name;
        if (s.type == imdk::kSota && s.alt_m != imdk::kAltUnknown) name += format(" %dm %d点", s.alt_m, s.points);
        if (s.area_changed) name += "（要確認）";
        text(g, kSmall, m.live() ? c.sub : c.dim, 22, y + 14, name, kWidth - 32);
    }
    const int track = kRows * kRowHeight;
    if (count > kRows)
        g.fillRect(kWidth - 3, kTop + track * first_ / count, 3, std::max(6, track * kRows / count), c.dim);
}

void Ui::draw_alerts(LovyanGFX& g, const Model& m) {
    const Palette& c = colors(m);
    const std::vector<Alert>& all = m.alerts.all();
    if (all.empty()) {
        text(g, kMiddle, c.text, 6, 30, "災危通報はありません");
        const LinkInfo& l = m.link;
        const bool receiving = l.had_l1s && m.now - l.l1s_ms < kL1sMs;
        text(g, kSmall, receiving ? c.good : c.sub, 6, 54,
             receiving ? "みちびき L1S 受信中" : l.l1s_ready ? "みちびき L1S 待機中"
                       : l.l1s_old_chip ? "受信機が古く L1S を受信できません" : "L1S に対応した受信機が必要です");
        text(g, kSmall, c.sub, 6, 78, m.settings.everywhere ? "通知：全国" : "通知：現在地に関係するもの");
        text(g, kSmall, c.sub, 6, 94, "E：通知の範囲　V：音量");
        return;
    }
    for (int i = 0; i < kRows && first_ + i < static_cast<int>(all.size()); ++i) {
        const Alert& a = all[static_cast<size_t>(first_ + i)];
        const int y = kTop + 1 + i * kRowHeight;
        if (first_ + i == selected_) g.fillRect(0, y - 1, kWidth, kRowHeight, c.select);
        uint32_t ink = c.text;
        if (a.superseded || a.match == imdk::AreaMatch::Elsewhere)
            ink = c.dim;
        else if (a.report.level == imdk::AlertLevel::Emergency)
            ink = c.bad;
        else if (a.report.level == imdk::AlertLevel::Warning)
            ink = c.wait;
        text(g, kMiddle, ink, 4, y - 1, alert_title(a), kWidth - 8);
        std::string sub = a.received;
        if (a.match != imdk::AreaMatch::Unknown) sub += std::string("　") + match_label(a.match);
        if (a.superseded) sub += "　終了";
        text(g, kSmall, c.sub, 12, y + 14, sub, kWidth - 16);
    }
}

void Ui::draw_receiver(LovyanGFX& g, const Model& m) {
    const Palette& c = colors(m);
    const LinkInfo& l = m.link;
    int y = kTop + 1;
    const auto line = [&](const char* label, const std::string& value, uint32_t color) {
        text(g, kSmall, c.sub, 4, y, label);
        text(g, kSmall, color, 58, y, value, kWidth - 62);
        y += 14;
    };
    std::string s = l.port;
    if (l.baud) s += format("　%d bps", l.baud);
    if (l.state == LinkInfo::State::Searching) s += "　確認中";
    line("受信機", s, c.text);
    s = l.fix.satellites >= 0 ? format("%d 機", l.fix.satellites) : "-";
    if (l.fix.hdop >= 0 && l.fix.hdop < 50) s += format("　HDOP %.1f", l.fix.hdop);
    line("衛星", s, c.text);
    const bool receiving = l.had_l1s && m.now - l.l1s_ms < kL1sMs;
    s = receiving ? "受信中" : l.l1s_ready ? "待機中" : l.l1s_old_chip ? "受信機が古い" : "受信機が非対応か未接続";
    if (!l.chip.empty()) s += "　" + l.chip;
    line("災危通報", s, receiving ? c.good : l.l1s_old_chip ? c.wait : c.text);
    const CardInfo& d = m.card;
    if (!d.mounted) {
        line("データ", "SD カードを読めません", c.bad);
    } else {
        line("データ", std::string("市区町村 ") + (d.muni ? "○" : "×") + "　公園の区域 " + (d.parks ? "○" : "×"),
             d.muni && d.parks ? c.text : c.wait);
        line("", format("SOTA %u　POTA のリスト ", static_cast<unsigned>(d.sota)) + (d.pota ? "○" : "×"),
             d.sota && d.pota ? c.text : c.wait);
    }
    static const char* const kVolume[] = {"なし", "小", "中", "大"};
    line("設定", format("範囲 %d km　音量 %s", m.settings.query.radius_km, kVolume[m.settings.volume & 3]), c.text);
    line("", std::string("通知 ") + (m.settings.everywhere ? "全国" : "現在地のみ") + "　音の回路 " + (m.sound_ok ? "○" : "×"),
         m.sound_ok ? c.text : c.wait);
    text(g, kSmall, c.sub, 4, 121, "いまどこロケーター " APP_VERSION);
    text_right(g, kSmall, c.sub, kWidth - 4, 121, "H：使い方");
}

void Ui::draw_reader(LovyanGFX& g, const Model& m) {
    const Palette& c = colors(m);
    uint32_t bar = c.line, ink = c.text;
    if (reader_.level > static_cast<int>(imdk::AlertLevel::Info)) {
        bar = reader_.level == static_cast<int>(imdk::AlertLevel::Emergency) ? c.bad : c.wait;
        ink = c.back;
    }
    g.fillRect(0, 0, kWidth, 20, bar);
    text(g, kMiddle, ink, 4, 2, reader_.title, kWidth - 8);

    g.setFont(kMiddle);
    int line = 0;
    reader_.more = false;
    const std::string& t = reader_.text;
    for (size_t at = 0; at < t.size(); ++line) {
        size_t n = fitting(g, t, at, kWidth - 12);
        if (!n && t[at] != '\n') n = char_size(t[at]);  // cannot happen with these fonts, but must not loop
        const int row = line - reader_.first;
        if (row >= kLines) {
            reader_.more = true;
            break;
        }
        if (row >= 0) text(g, kMiddle, c.text, 4, 23 + row * kLineHeight, t.substr(at, n));
        at += n;
        if (at < t.size() && t[at] == '\n') ++at;
    }
    if (reader_.first) g.fillTriangle(kWidth - 7, 25, kWidth - 3, 31, kWidth - 11, 31, c.sub);
    if (reader_.more) g.fillTriangle(kWidth - 7, 131, kWidth - 3, 125, kWidth - 11, 125, c.sub);
}
