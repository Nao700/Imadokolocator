// The disaster reports received so far, and the window that lists them.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "alert_map.h"
#include "imdk/l1s.h"
#include "theme.h"

struct Alert {
    imdk::L1sReport report;
    std::wstring received;      // local time of the first reception
    ULONGLONG last_tick = 0;    // GetTickCount64 of the last reception
    bool superseded = false;    // cancelled, and not repeated since
    imdk::AreaMatch match = imdk::AreaMatch::Unknown;  // with the current position
    bool notified = false;      // the user has been told, or need not be
};

class AlertLog {
public:
    enum class Added {
        Known,    // a repetition
        Changed,  // more of a report that comes in pages
        New,
    };
    Added add(const imdk::L1sReport& r);
    void clear() { alerts_.clear(); }
    // The current position. True when this changes how a report concerns it.
    bool set_place(bool known, uint32_t municipality, double lat, double lon);
    bool place_known() const { return place_known_; }
    double lat() const { return lat_; }
    double lon() const { return lon_; }
    // The most serious report the user has to be told about, null when there is
    // none. It and all others are not returned again. Reports for elsewhere
    // stay untold unless `everywhere`: the position may move there.
    const Alert* take_news(bool everywhere);
    // Newest first.
    const std::vector<Alert>& all() const { return alerts_; }
    // Still being broadcast, or was a moment ago.
    static bool current(const Alert& a);
    // The most serious current report, the newest of these; null when there is
    // none. Those for elsewhere come last.
    const Alert* top() const;
    int current_count() const;

private:
    std::vector<Alert> alerts_;
    bool place_known_ = false;
    uint32_t municipality_ = 0;
    double lat_ = 0, lon_ = 0;
};

class AlertWindow {
public:
    AlertWindow(const AlertLog& log, Theme& theme) : log_(log), theme_(theme), map_(theme) {}
    ~AlertWindow() {
        if (font_) DeleteObject(font_);
    }
    // Opens the window, or brings it to the front, with this report selected.
    void show(HWND owner, HINSTANCE inst, const Alert* select);
    void refresh();      // the log changed
    void apply_theme();  // the colours changed
    HWND window() const { return wnd_; }
    // Whether to notify of reports for elsewhere too.
    bool everywhere() const { return everywhere_; }
    void set_everywhere(bool on) { everywhere_ = on; }

private:
    static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp);
    LRESULT handle(UINT m, WPARAM wp, LPARAM lp);
    void create_children();
    void make_font();
    void layout();
    void show_selected();
    int px(int v) const { return MulDiv(v, static_cast<int>(dpi_), 96); }

    const AlertLog& log_;
    Theme& theme_;
    HINSTANCE inst_ = nullptr;
    HWND wnd_ = nullptr, list_ = nullptr, text_ = nullptr, check_ = nullptr, map_wnd_ = nullptr;
    AlertMap map_;
    bool everywhere_ = false;
    HFONT font_ = nullptr;
    UINT dpi_ = 96;
    std::string selected_;  // key of the selected report
    std::wstring shown_;    // what the text box holds
};

const wchar_t* alert_label(const imdk::L1sReport& r);  // "緊急", "警報", "情報", "訓練・試験", "取消・解除"
const wchar_t* match_label(imdk::AreaMatch m);          // "対象", "周辺", "対象外", "―"
std::wstring widen(const std::string& s);
