// いまどこロケーター, Windows version.
//
// One window: the receiver controls, the current position with its JCC / JCG,
// POTA and SOTA references, and the list of spots around it.

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dbt.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "imdk/geo.h"
#include "imdk/muni.h"
#include "imdk/operating_place.h"
#include "imdk/parks.h"
#include "imdk/spot_files.h"
#include "imdk/spots.h"
#include "imdk/wsjtx.h"
#include "alerts.h"
#include "jlog_dialog.h"
#include "jlog_link.h"
#include "lan_link.h"
#include "ports.h"
#include "receiver.h"
#include "spot_download.h"
#include "theme.h"
#include "wsjtx_link.h"

namespace {

constexpr UINT WM_RECEIVER = WM_APP + 1;
constexpr UINT WM_TRAY = WM_APP + 2;
constexpr UINT WM_LAN = WM_APP + 3;
constexpr UINT WM_SPOTS = WM_APP + 4;
enum : int { IDC_PORT = 100, IDC_BAUD, IDC_CONNECT, IDC_REPLAY, IDC_RADIUS, IDC_POTA, IDC_SOTA, IDC_LIST, IDC_ALERTS, IDC_JLOG, IDC_JLOG_TARGET, IDC_WSJTX, IDC_COPY_GRID, IDC_UPDATE };
enum : UINT_PTR { TIMER_TICK = 1, TIMER_PORTS, TIMER_COPIED };

constexpr int kBauds[] = {0, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800};
constexpr int kRadiiKm[] = {5, 10, 20, 50};
constexpr ULONGLONG kStaleMs = 5000;   // without a new position for this long, the fix is lost
constexpr ULONGLONG kL1sMs = 60000;   // L1S messages arrive every few seconds while the satellite is in view
constexpr ULONGLONG kJlogMs = 5000;    // the place is repeated for a JLOG started later
constexpr ULONGLONG kLookupMs = 900;   // some receivers send 10 positions a second

template <class... A>
std::wstring format(const wchar_t* f, A... a) {
    wchar_t b[256];
    b[0] = 0;
    _snwprintf(b, 255, f, a...);
    b[255] = 0;
    return b;
}

std::wstring format_distance(double m) {
    return m < 1000 ? format(L"%.0f m", m) : format(L"%.1f km", m / 1000);
}

// Parks with a known area are measured to its edge, everything else to its point.
std::wstring format_place(const imdk::Spot& s) {
    if (s.inside) return L"区域内";
    return (s.has_area ? L"区域まで " : L"") + format_distance(s.distance_m);
}

std::wstring module_dir() {
    wchar_t path[1024] = {};
    GetModuleFileNameW(nullptr, path, 1023);
    std::wstring s = path;
    return s.substr(0, s.find_last_of(L"\\/"));
}

bool load_file(const std::wstring& path, std::vector<uint8_t>& out) {
    std::FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    out.resize(n > 0 ? static_cast<size_t>(n) : 0);
    const bool ok = !out.empty() && std::fread(out.data(), 1, out.size(), f) == out.size();
    std::fclose(f);
    return ok;
}

// The receiver's UTC as Japan time. The date is left out until it is known.
std::wstring format_jst(const imdk::Fix& f) {
    if (!f.has_time) return {};
    if (!f.has_date) return format(L"%02d:%02d:%02d JST", (f.hour + 9) % 24, f.minute, f.second);
    SYSTEMTIME st = {};
    st.wYear = static_cast<WORD>(f.year);
    st.wMonth = static_cast<WORD>(f.month);
    st.wDay = static_cast<WORD>(f.day);
    st.wHour = static_cast<WORD>(f.hour);
    st.wMinute = static_cast<WORD>(f.minute);
    st.wSecond = static_cast<WORD>(std::min(f.second, 59));  // leap second
    FILETIME ft;
    if (!SystemTimeToFileTime(&st, &ft)) return {};
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    u.QuadPart += 9ull * 3600 * 10000000;
    ft.dwLowDateTime = u.LowPart;
    ft.dwHighDateTime = u.HighPart;
    FileTimeToSystemTime(&ft, &st);
    return format(L"%04d-%02d-%02d %02d:%02d:%02d JST", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                  st.wSecond);
}

class Settings {
public:
    Settings() {
        wchar_t dir[MAX_PATH] = {};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, dir))) {
            path_ = std::wstring(dir) + L"\\imadoko-locator";
            CreateDirectoryW(path_.c_str(), nullptr);
            path_ += L"\\settings.ini";
        }
    }
    int get(const wchar_t* key, int fallback) const {
        return static_cast<int>(GetPrivateProfileIntW(L"app", key, fallback, path_.c_str()));
    }
    std::wstring get(const wchar_t* key) const {
        wchar_t b[128] = {};
        GetPrivateProfileStringW(L"app", key, L"", b, 128, path_.c_str());
        return b;
    }
    void set(const wchar_t* key, const std::wstring& v) const {
        WritePrivateProfileStringW(L"app", key, v.c_str(), path_.c_str());
    }
    void set(const wchar_t* key, int v) const { set(key, std::to_wstring(v)); }
    std::wstring file(const wchar_t* name) const { return path_.substr(0, path_.find_last_of(L'\\') + 1) + name; }

private:
    std::wstring path_;
};

struct Row {
    std::wstring cell[7];
};

class App {
public:
    bool create(HINSTANCE inst, int show);
    void replay(const std::wstring& path);
    HWND window() const { return wnd_; }
    HWND alerts() const { return alert_window_.window(); }

private:
    static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp);
    LRESULT handle(UINT m, WPARAM wp, LPARAM lp);

    int px(int v) const { return MulDiv(v, static_cast<int>(dpi_), 96); }
    void on_create();
    void on_destroy();
    void on_command(int id, int code);
    void load_data();
    void load_spots();
    void start_downloads();
    void on_downloads();
    std::wstring spots_text() const;
    void make_fonts();
    void apply_theme();
    void layout();
    void refresh_ports(const std::wstring& select);
    std::wstring selected_port() const;
    void connect_port();
    void toggle_connection();
    void choose_replay();
    void update_controls();
    void on_receiver(bool force_lookup);
    void look_up();
    void on_reports();
    void place_alerts();
    void tell_news();
    void restore_place();
    void save_place() const;
    void send_place();
    void send_grid();
    void copy_grid();
    void stop_sending();
    void start_lan();
    void choose_jlog_target();
    std::wstring sending_text() const;
    std::wstring jlog_text() const;
    void forget_alerts();
    void notify(const Alert& a);
    void remove_notification();
    void draw_banner(HDC dc);
    void paint();
    void draw(HDC dc, const RECT& client);
    void card(HDC dc, RECT r, const wchar_t* label, const std::wstring& main, const std::wstring& sub, bool large);
    void text(HDC dc, HFONT font, COLORREF color, RECT r, const std::wstring& s, UINT flags = 0);
    std::wstring status_text(COLORREF& color) const;
    // Connected or replaying; a replay that has ended no longer counts.
    bool busy() const {
        return receiver_.running() && st_.state != LinkState::Finished &&
               !(replaying_ && st_.state == LinkState::Lost);
    }
    bool live() const { return st_.fix_tick && GetTickCount64() - st_.fix_tick < kStaleMs; }
    HWND child(const wchar_t* cls, const wchar_t* label, DWORD style, int id);
    int radius_km() const { return kRadiiKm[std::max(0, ComboBox_GetCurSel(radius_))]; }

    HINSTANCE inst_ = nullptr;
    HWND wnd_ = nullptr, port_ = nullptr, baud_ = nullptr, connect_ = nullptr, replay_ = nullptr, radius_ = nullptr,
         pota_ = nullptr, sota_ = nullptr, list_ = nullptr, alerts_button_ = nullptr, jlog_ = nullptr, jlog_target_ = nullptr,
         wsjtx_ = nullptr, copy_grid_ = nullptr, update_ = nullptr;
    UINT dpi_ = 96;
    HFONT font_ = nullptr, font_small_ = nullptr, font_big_ = nullptr, font_mid_ = nullptr;
    Theme theme_;
    RECT status_rect_ = {}, banner_rect_ = {}, place_rect_ = {}, grid_rect_ = {}, card_rect_[3] = {}, list_label_ = {}, footer_ = {};

    Settings settings_;
    std::wstring data_dir_, data_error_;
    std::vector<uint8_t> muni_bytes_, spot_bytes_, park_bytes_;
    std::string all_spots_;          // spots.bin with the downloaded lists in it
    std::wstring spots_date_;        // of the older one of the lists
    bool have_pota_ = false, have_sota_ = false;
    SpotDownload downloads_[2];      // POTA, SOTA
    bool downloading_ = false, download_failed_ = false;
    imdk::MemorySource muni_src_{nullptr, 0}, spot_src_{nullptr, 0}, park_src_{nullptr, 0};
    imdk::MuniData muni_;
    imdk::SpotData spots_;
    imdk::ParkData parks_;

    std::vector<PortInfo> ports_;
    Receiver receiver_;
    ReceiverStatus st_;
    bool replaying_ = false;
    int last_baud_ = 0;

    AlertLog alerts_;
    AlertWindow alert_window_{alerts_, theme_};
    bool banner_ = false;    // from the first disaster report on
    bool in_tray_ = false;   // the notification needs an icon there
    std::string notified_;   // key of the report in the notification

    JlogLink jlog_link_;     // on this PC
    LanLink lan_link_;       // on another one, when jlog_lan_ is set
    bool jlog_lan_ = false;
    bool jlog_failed_ = false;
    std::string jlog_sent_;  // the last message, without its time
    ULONGLONG jlog_tick_ = 0;

    WsjtxLink wsjtx_link_;
    imdk::SteadyGrid steady_grid_;

    // The last position looked up, and its answers.
    ULONGLONG lookup_tick_ = 0, looked_fix_tick_ = 0;
    bool have_place_ = false, have_muni_ = false;
    bool place_replayed_ = false;  // from a file, so not where the user is
    imdk::Fix place_fix_;
    imdk::Municipality place_;
    std::vector<imdk::Spot> here_pota_, here_sota_;
    std::vector<Row> rows_;
};

HWND App::child(const wchar_t* cls, const wchar_t* label, DWORD style, int id) {
    return CreateWindowExW(0, cls, label, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, 0, 0, 10, 10, wnd_,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst_, nullptr);
}

bool App::create(HINSTANCE inst, int show) {
    inst_ = inst;
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"ImadokoLocator";
    if (!RegisterClassExW(&wc)) return false;
    const UINT dpi = GetDpiForSystem();
    if (!CreateWindowExW(0, wc.lpszClassName, L"いまどこロケーター", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                         CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(920, dpi, 96), MulDiv(740, dpi, 96), nullptr, nullptr,
                         inst, this))
        return false;
    ShowWindow(wnd_, show);
    return true;
}

LRESULT CALLBACK App::proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_NCCREATE) {
        App* self = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->wnd_ = w;
        SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    App* self = reinterpret_cast<App*>(GetWindowLongPtrW(w, GWLP_USERDATA));
    return self ? self->handle(m, wp, lp) : DefWindowProcW(w, m, wp, lp);
}

LRESULT App::handle(UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_CREATE:
            on_create();
            return 0;
        case WM_SIZE:
            layout();
            return 0;
        case WM_GETMINMAXINFO: {
            MINMAXINFO* info = reinterpret_cast<MINMAXINFO*>(lp);
            info->ptMinTrackSize = {px(900), px(540)};
            return 0;
        }
        case WM_DPICHANGED: {
            dpi_ = HIWORD(wp);
            make_fonts();
            const RECT* r = reinterpret_cast<const RECT*>(lp);
            SetWindowPos(wnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            layout();
            return 0;
        }
        case WM_PAINT:
            paint();
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_CTLCOLORSTATIC:
            if (reinterpret_cast<HWND>(lp) == jlog_ || reinterpret_cast<HWND>(lp) == wsjtx_) {  // lies on the card with the place
                SetBkColor(reinterpret_cast<HDC>(wp), theme_.colors().card);
                SetTextColor(reinterpret_cast<HDC>(wp), theme_.colors().text);
                SetDCBrushColor(reinterpret_cast<HDC>(wp), theme_.colors().card);
                return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
            }
            SetBkColor(reinterpret_cast<HDC>(wp), theme_.colors().back);
            SetTextColor(reinterpret_cast<HDC>(wp), theme_.colors().text);
            return reinterpret_cast<LRESULT>(theme_.back_brush());
        case WM_CTLCOLORLISTBOX:  // the drop-down part of the combo boxes
            if (!theme_.dark()) break;
            SetBkColor(reinterpret_cast<HDC>(wp), theme_.colors().control);
            SetTextColor(reinterpret_cast<HDC>(wp), theme_.colors().text);
            return reinterpret_cast<LRESULT>(theme_.control_brush());
        case WM_TRAY:
            if (LOWORD(lp) == NIN_BALLOONUSERCLICK || LOWORD(lp) == WM_LBUTTONUP) {
                const Alert* select = alerts_.top();
                for (const Alert& a : alerts_.all())
                    if (a.report.key == notified_) select = &a;
                alert_window_.show(wnd_, inst_, select);
                remove_notification();
            } else if (LOWORD(lp) == NIN_BALLOONTIMEOUT) {
                remove_notification();
            }
            return 0;
        case WM_SETTINGCHANGE:
        case WM_SYSCOLORCHANGE:
            if (theme_.update()) apply_theme();
            break;
        case WM_COMMAND:
            on_command(LOWORD(wp), HIWORD(wp));
            return 0;
        case WM_NOTIFY: {
            NMHDR* h = reinterpret_cast<NMHDR*>(lp);
            if (h->idFrom == IDC_LIST && h->code == LVN_GETDISPINFOW) {
                LVITEMW& it = reinterpret_cast<NMLVDISPINFOW*>(lp)->item;
                if ((it.mask & LVIF_TEXT) && it.iItem >= 0 && it.iItem < static_cast<int>(rows_.size()) &&
                    it.iSubItem < 7)
                    lstrcpynW(it.pszText, rows_[it.iItem].cell[it.iSubItem].c_str(), it.cchTextMax);
            }
            if (h->code == NM_CUSTOMDRAW) {
                switch (h->idFrom) {
                    case IDC_CONNECT:
                    case IDC_REPLAY:
                    case IDC_ALERTS:
                    case IDC_UPDATE:
                        return theme_.draw_button(*reinterpret_cast<NMCUSTOMDRAW*>(lp), false);
                    case IDC_POTA:
                    case IDC_SOTA:
                        return theme_.draw_button(*reinterpret_cast<NMCUSTOMDRAW*>(lp), true);
                    case IDC_JLOG_TARGET:
                    case IDC_COPY_GRID:
                        return theme_.draw_button(*reinterpret_cast<NMCUSTOMDRAW*>(lp), false, true);
                    case IDC_JLOG:
                    case IDC_WSJTX:
                        return theme_.draw_button(*reinterpret_cast<NMCUSTOMDRAW*>(lp), true, true);
                    case IDC_LIST:
                        return theme_.draw_list(*reinterpret_cast<NMLVCUSTOMDRAW*>(lp));
                }
            }
            return 0;
        }
        case WM_LAN: {
            const std::wstring before = sending_text();
            lan_link_.on_socket();
            if (sending_text() != before) InvalidateRect(wnd_, &status_rect_, FALSE);
            return 0;
        }
        case WM_SPOTS:
            on_downloads();
            return 0;
        case WM_RECEIVER:
            on_receiver(false);
            return 0;
        case WM_TIMER:
            if (wp == TIMER_TICK) {
                on_receiver(false);
            } else if (wp == TIMER_PORTS) {
                KillTimer(wnd_, TIMER_PORTS);
                if (!busy()) refresh_ports(selected_port());
            } else if (wp == TIMER_COPIED) {
                KillTimer(wnd_, TIMER_COPIED);
                SetWindowTextW(copy_grid_, L"コピー");
            }
            return 0;
        case WM_DEVICECHANGE:
            // Several of these arrive while a device is being set up.
            if (wp == DBT_DEVNODES_CHANGED) SetTimer(wnd_, TIMER_PORTS, 500, nullptr);
            return TRUE;
        case WM_DESTROY:
            on_destroy();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(wnd_, m, wp, lp);
}

void App::on_create() {
    dpi_ = GetDpiForWindow(wnd_);
    load_data();

    port_ = child(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, IDC_PORT);
    baud_ = child(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, IDC_BAUD);
    connect_ = child(L"BUTTON", L"接続", BS_PUSHBUTTON, IDC_CONNECT);
    replay_ = child(L"BUTTON", L"NMEA ファイルを再生...", BS_PUSHBUTTON, IDC_REPLAY);
    radius_ = child(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, IDC_RADIUS);
    pota_ = child(L"BUTTON", L"POTA", BS_AUTOCHECKBOX, IDC_POTA);
    sota_ = child(L"BUTTON", L"SOTA", BS_AUTOCHECKBOX, IDC_SOTA);
    list_ = child(WC_LISTVIEWW, L"", LVS_REPORT | LVS_OWNERDATA | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_BORDER, IDC_LIST);
    ListView_SetExtendedListViewStyle(list_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);

    alerts_button_ = child(L"BUTTON", L"災危通報の一覧", BS_PUSHBUTTON, IDC_ALERTS);
    ShowWindow(alerts_button_, SW_HIDE);
    jlog_ = child(L"BUTTON", L"JLOG へ送る", BS_AUTOCHECKBOX, IDC_JLOG);
    jlog_target_ = child(L"BUTTON", L"送り先...", BS_PUSHBUTTON, IDC_JLOG_TARGET);
    wsjtx_ = child(L"BUTTON", L"WSJT-X へグリッドを送る", BS_AUTOCHECKBOX, IDC_WSJTX);
    copy_grid_ = child(L"BUTTON", L"コピー", BS_PUSHBUTTON, IDC_COPY_GRID);
    EnableWindow(copy_grid_, FALSE);
    update_ = child(L"BUTTON", L"リストを更新", BS_PUSHBUTTON, IDC_UPDATE);

    const wchar_t* const titles[] = {L"種別", L"番号", L"名前", L"標高", L"得点", L"方位（真北基準）", L"距離"};
    for (int i = 0; i < 7; ++i) {
        LVCOLUMNW c = {};
        c.mask = LVCF_TEXT | LVCF_FMT | LVCF_WIDTH;
        c.fmt = i == 3 || i == 4 || i == 6 ? LVCFMT_RIGHT : LVCFMT_LEFT;
        c.cx = 50;
        c.pszText = const_cast<wchar_t*>(titles[i]);
        ListView_InsertColumn(list_, i, &c);
    }

    for (int b : kBauds) ComboBox_AddString(baud_, b ? format(L"%d bps", b).c_str() : L"速度 自動");
    for (int r : kRadiiKm) ComboBox_AddString(radius_, format(L"%d km 以内", r).c_str());
    const auto select = [](HWND combo, const int* values, int n, int value) {
        const int* p = std::find(values, values + n, value);
        ComboBox_SetCurSel(combo, p == values + n ? 0 : static_cast<int>(p - values));
    };
    select(baud_, kBauds, ARRAYSIZE(kBauds), settings_.get(L"baud", 0));
    select(radius_, kRadiiKm, ARRAYSIZE(kRadiiKm), settings_.get(L"radius_km", 20));
    Button_SetCheck(pota_, settings_.get(L"pota", 1));
    Button_SetCheck(sota_, settings_.get(L"sota", 1));
    Button_SetCheck(jlog_, settings_.get(L"jlog", 0));
    Button_SetCheck(wsjtx_, settings_.get(L"wsjtx", 0));
    jlog_lan_ = settings_.get(L"jlog_lan", 0) != 0;
    if (Button_GetCheck(jlog_)) start_lan();
    last_baud_ = settings_.get(L"last_baud", 0);
    alert_window_.set_everywhere(settings_.get(L"alerts_everywhere", 0) != 0);
    restore_place();

    make_fonts();
    theme_.update();
    apply_theme();
    receiver_.set_target(wnd_, WM_RECEIVER);
    const std::wstring last_port = settings_.get(L"port");
    refresh_ports(last_port);
    // Carry on with the receiver that was in use when the app was closed.
    if (settings_.get(L"connected", 0) && !last_port.empty() && selected_port() == last_port) connect_port();
    on_receiver(false);
    update_controls();
    SetTimer(wnd_, TIMER_TICK, 1000, nullptr);
    // At the first start, and again until it has worked once.
    if (!have_pota_ && settings_.get(L"spots_auto", 1)) start_downloads();
}

void App::on_destroy() {
    settings_.set(L"connected", receiver_.running() && !replaying_ ? 1 : 0);
    settings_.set(L"port", selected_port());
    settings_.set(L"baud", kBauds[std::max(0, ComboBox_GetCurSel(baud_))]);
    settings_.set(L"last_baud", last_baud_);
    settings_.set(L"radius_km", radius_km());
    settings_.set(L"pota", Button_GetCheck(pota_));
    settings_.set(L"sota", Button_GetCheck(sota_));
    settings_.set(L"jlog", Button_GetCheck(jlog_));
    settings_.set(L"wsjtx", Button_GetCheck(wsjtx_));
    if (Button_GetCheck(jlog_)) stop_sending();
    settings_.set(L"alerts_everywhere", alert_window_.everywhere());
    save_place();
    receiver_.stop();
    remove_notification();
    if (alert_window_.window()) DestroyWindow(alert_window_.window());
}

void App::load_data() {
    data_dir_ = module_dir() + L"\\data";
    if (load_file(data_dir_ + L"\\muni.bin", muni_bytes_)) {
        muni_src_ = imdk::MemorySource(muni_bytes_.data(), static_cast<uint32_t>(muni_bytes_.size()));
        muni_.open(muni_src_);
    }
    load_file(data_dir_ + L"\\spots.bin", spot_bytes_);
    load_spots();
    if (load_file(data_dir_ + L"\\parks.bin", park_bytes_)) {
        park_src_ = imdk::MemorySource(park_bytes_.data(), static_cast<uint32_t>(park_bytes_.size()));
        parks_.open(park_src_);
    }
    const auto missing = [this](bool ok, const wchar_t* name) {
        if (!ok) data_error_ += (data_error_.empty() ? L"" : L"、") + std::wstring(name);
    };
    missing(muni_.is_open(), L"muni.bin");
    missing(spots_.is_open(), L"spots.bin");
    missing(parks_.is_open(), L"parks.bin");
}

// The lists that come with the app, with the downloaded ones in their place.
void App::load_spots() {
    const wchar_t* const names[] = {L"pota.bin", L"sota.bin"};
    std::vector<uint8_t> bytes[2];
    imdk::MemorySource base(spot_bytes_.data(), static_cast<uint32_t>(spot_bytes_.size()));
    imdk::MemorySource lists[2] = {{nullptr, 0}, {nullptr, 0}};
    spots_date_.clear();
    for (int i = 0; i < 2; ++i) {
        const std::wstring file = settings_.file(names[i]);
        if (!load_file(file, bytes[i])) continue;
        lists[i] = imdk::MemorySource(bytes[i].data(), static_cast<uint32_t>(bytes[i].size()));
        if (!imdk::count_spots(lists[i], i ? imdk::kSota : imdk::kPota)) continue;
        WIN32_FILE_ATTRIBUTE_DATA a;
        FILETIME local;
        SYSTEMTIME t;
        if (!GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &a) ||
            !FileTimeToLocalFileTime(&a.ftLastWriteTime, &local) || !FileTimeToSystemTime(&local, &t))
            continue;
        const std::wstring date = format(L"%04d-%02d-%02d", t.wYear, t.wMonth, t.wDay);
        if (spots_date_.empty() || date < spots_date_) spots_date_ = date;
    }
    all_spots_ = imdk::merge_spots(&base, &lists[0], &lists[1]);
    spot_src_ = imdk::MemorySource(all_spots_.data(), static_cast<uint32_t>(all_spots_.size()));
    spots_.open(spot_src_);
    have_pota_ = imdk::count_spots(spot_src_, imdk::kPota) != 0;
    have_sota_ = imdk::count_spots(spot_src_, imdk::kSota) != 0;
}

void App::start_downloads() {
    const auto url = [this](const wchar_t* key, const char* usual) {
        const std::wstring s = settings_.get(key);  // for tests
        return s.empty() ? widen(usual) : s;
    };
    downloads_[0].start(wnd_, WM_SPOTS, imdk::kPota, url(L"pota_url", imdk::kPotaListUrl), settings_.file(L"pota.bin"));
    downloads_[1].start(wnd_, WM_SPOTS, imdk::kSota, url(L"sota_url", imdk::kSotaListUrl), settings_.file(L"sota.bin"));
    downloading_ = true;
    EnableWindow(update_, FALSE);
    InvalidateRect(wnd_, &list_label_, FALSE);
}

void App::on_downloads() {
    InvalidateRect(wnd_, &list_label_, FALSE);
    for (const SpotDownload& d : downloads_)
        if (d.state() == SpotDownload::State::Running) return;
    if (!downloading_) return;  // a message that was still on its way
    downloading_ = false;
    download_failed_ = false;
    for (const SpotDownload& d : downloads_) download_failed_ |= d.state() == SpotDownload::State::Failed;
    EnableWindow(update_, TRUE);
    load_spots();
    on_receiver(true);
}

std::wstring App::spots_text() const {
    if (downloading_) {
        std::wstring s = L"取得中";
        for (int i = 0; i < 2; ++i) {
            s += i ? L"　SOTA" : L"　POTA";
            if (downloads_[i].state() == SpotDownload::State::Done) s += L" 完了";
            else if (downloads_[i].state() == SpotDownload::State::Failed) s += L" 失敗";
            else if (downloads_[i].percent() >= 0) s += format(L" %d%%", downloads_[i].percent());
        }
        return s;
    }
    if (download_failed_) return L"リストを取得できませんでした（要ネット接続）";
    if (!have_pota_) return L"POTA のリストが未取得です（要ネット接続）";
    return spots_date_.empty() ? L"" : L"リスト取得日 " + spots_date_;
}

void App::make_fonts() {
    for (HFONT* f : {&font_, &font_small_, &font_mid_, &font_big_})
        if (*f) DeleteObject(*f);
    const auto make = [this](int size, int weight) {
        return CreateFontW(-px(size), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                           L"Yu Gothic UI");
    };
    font_ = make(14, FW_NORMAL);
    font_small_ = make(12, FW_NORMAL);
    font_mid_ = make(24, FW_SEMIBOLD);
    font_big_ = make(32, FW_SEMIBOLD);
    for (HWND w : {port_, baud_, connect_, replay_, radius_, pota_, sota_, list_, alerts_button_, jlog_, jlog_target_,
                   wsjtx_, copy_grid_, update_})
        if (w) SendMessageW(w, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
}

void App::apply_theme() {
    theme_.apply_window(wnd_);
    for (HWND w : {port_, baud_, radius_}) theme_.apply_combo(w);
    theme_.apply_list(list_);
    alert_window_.apply_theme();
    RedrawWindow(wnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void App::layout() {
    if (!list_) return;
    RECT c;
    GetClientRect(wnd_, &c);
    const int m = px(16), gap = px(8), right = c.right - m, h = px(28);
    const auto put = [](HWND w, int x, int y, int cx, int cy) { SetWindowPos(w, nullptr, x, y, cx, cy, SWP_NOZORDER | SWP_NOCOPYBITS); };

    int y = px(12);
    const int bw = px(110), cw = px(100), rw = px(190);
    const int pw = std::min(px(360), right - m - bw - cw - rw - gap * 3);
    int x = m;
    put(port_, x, y, pw, px(300));
    put(baud_, x += pw + gap, y, bw, px(300));
    put(connect_, x += bw + gap, y - px(1), cw, h);
    put(replay_, right - rw, y - px(1), rw, h);

    y += h + px(10);
    status_rect_ = {m, y, right, y + px(24)};
    y = status_rect_.bottom + px(8);
    if (banner_) {
        banner_rect_ = {m, y, right, y + px(44)};
        put(alerts_button_, right - px(8) - px(130), y + px(8), px(130), h);
        y = banner_rect_.bottom + gap;
    }
    place_rect_ = {m, y, right, y + px(104)};
    put(jlog_target_, right - px(14) - px(84), y + px(8), px(84), px(26));
    put(jlog_, right - px(14) - px(84) - gap - px(112), y + px(9), px(112), px(24));
    put(wsjtx_, right - px(14) - px(184), y + px(42), px(184), px(24));
    y = place_rect_.bottom + gap;
    grid_rect_ = {m, y, m + px(150), y + px(100)};
    put(copy_grid_, m + px(14), y + px(64), px(122), px(26));
    const int left = grid_rect_.right + gap, w3 = (right - left - gap * 2) / 3;
    for (int i = 0; i < 3; ++i) card_rect_[i] = {left + i * (w3 + gap), y, left + i * (w3 + gap) + w3, y + px(100)};
    card_rect_[2].right = right;
    y = card_rect_[0].bottom + px(14);

    put(sota_, right - px(66), y, px(66), h);
    put(pota_, right - px(140), y, px(66), h);
    put(radius_, right - px(140) - gap - px(120), y, px(120), px(200));
    put(update_, right - px(140) - gap * 2 - px(120) - px(110), y, px(110), h);
    list_label_ = {m, y, right - px(140) - gap * 3 - px(120) - px(110), y + h};
    y += h + px(8);
    footer_ = {m, c.bottom - px(28), right, c.bottom - px(6)};
    const int lw = right - m;
    put(list_, m, y, lw, std::max(px(40), static_cast<int>(footer_.top) - px(6) - y));

    const int fixed[] = {60, 110, 0, 72, 56, 136, 130};
    int rest = lw - GetSystemMetricsForDpi(SM_CXVSCROLL, dpi_) - px(4);
    for (int v : fixed) rest -= px(v);
    for (int i = 0; i < 7; ++i) ListView_SetColumnWidth(list_, i, fixed[i] ? px(fixed[i]) : std::max(rest, px(120)));
    InvalidateRect(wnd_, nullptr, FALSE);
}

void App::refresh_ports(const std::wstring& select) {
    ports_ = list_ports();
    ComboBox_ResetContent(port_);
    int sel = 0;
    for (size_t i = 0; i < ports_.size(); ++i) {
        ComboBox_AddString(port_, ports_[i].label.c_str());
        if (ports_[i].name == select) sel = static_cast<int>(i);
    }
    if (ports_.empty()) ComboBox_AddString(port_, L"受信機（COM ポート）が見つかりません");
    ComboBox_SetCurSel(port_, sel);
    update_controls();
}

std::wstring App::selected_port() const {
    const int i = ComboBox_GetCurSel(port_);
    return i >= 0 && i < static_cast<int>(ports_.size()) ? ports_[i].name : std::wstring();
}

void App::connect_port() {
    const std::wstring port = selected_port();
    if (port.empty()) return;
    if (replaying_) {  // recorded reports are not news, nor is this the recorded place
        forget_alerts();
        restore_place();
    }
    replaying_ = false;
    receiver_.start_serial(port, kBauds[std::max(0, ComboBox_GetCurSel(baud_))], last_baud_);
}

void App::toggle_connection() {
    if (busy())
        receiver_.stop();
    else
        connect_port();
    on_receiver(false);
    update_controls();
}

void App::choose_replay() {
    wchar_t path[1024] = {};
    OPENFILENAMEW o = {};
    o.lStructSize = sizeof o;
    o.hwndOwner = wnd_;
    o.lpstrFilter = L"NMEA ログ (*.nmea;*.txt;*.log)\0*.nmea;*.txt;*.log\0すべてのファイル\0*.*\0";
    o.lpstrFile = path;
    o.nMaxFile = 1024;
    o.lpstrTitle = L"再生する NMEA ファイルを選択";
    o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return;
    replay(path);
}

void App::replay(const std::wstring& path) {
    forget_alerts();
    save_place();
    replaying_ = true;
    receiver_.start_replay(path);
    on_receiver(false);
    update_controls();
}

void App::update_controls() {
    const bool run = busy();
    SetWindowTextW(connect_, !run ? L"接続" : replaying_ ? L"停止" : L"切断");
    EnableWindow(connect_, run || !ports_.empty());
    EnableWindow(port_, !run && !ports_.empty());
    EnableWindow(baud_, !run);
}

void App::on_command(int id, int code) {
    if (id == IDC_CONNECT && code == BN_CLICKED) toggle_connection();
    if (id == IDC_ALERTS && code == BN_CLICKED) alert_window_.show(wnd_, inst_, alerts_.top());
    if (id == IDC_JLOG && code == BN_CLICKED) {
        if (Button_GetCheck(jlog_)) {
            start_lan();
            send_place();
        } else {
            stop_sending();
        }
        InvalidateRect(wnd_, nullptr, FALSE);
    }
    if (id == IDC_WSJTX && code == BN_CLICKED) {
        if (Button_GetCheck(wsjtx_))
            send_grid();
        else
            wsjtx_link_.stop();
        InvalidateRect(wnd_, &status_rect_, FALSE);
    }
    if (id == IDC_COPY_GRID && code == BN_CLICKED) copy_grid();
    if (id == IDC_UPDATE && code == BN_CLICKED) start_downloads();
    if (id == IDC_JLOG_TARGET && code == BN_CLICKED) choose_jlog_target();
    if (id == IDC_REPLAY && code == BN_CLICKED) choose_replay();
    if ((id == IDC_POTA || id == IDC_SOTA) && code == BN_CLICKED) on_receiver(true);
    if (id == IDC_RADIUS && code == CBN_SELCHANGE) on_receiver(true);
}

void App::on_receiver(bool force_lookup) {
    const bool was_busy = busy();
    st_ = receiver_.status();
    if (busy() != was_busy) update_controls();
    if (st_.state == LinkState::Receiving && st_.baud) last_baud_ = st_.first_baud ? st_.first_baud : st_.baud;
    const ULONGLONG now = GetTickCount64();
    if (st_.fix.valid && st_.fix_tick != looked_fix_tick_ && now - lookup_tick_ >= kLookupMs) {
        place_fix_ = st_.fix;
        place_replayed_ = replaying_;
        looked_fix_tick_ = st_.fix_tick;
        lookup_tick_ = now;
        if (!have_place_) EnableWindow(copy_grid_, TRUE);
        have_place_ = true;
        force_lookup = true;
    }
    if (force_lookup && have_place_) {
        look_up();
        place_alerts();
    }
    send_place();
    send_grid();
    on_reports();  // after the position, which decides on the notification
    RECT top;
    GetClientRect(wnd_, &top);
    InvalidateRect(wnd_, &top, FALSE);
}

void App::on_reports() {
    bool changed = false;
    for (const imdk::L1sReport& r : receiver_.take_reports()) changed |= alerts_.add(r) != AlertLog::Added::Known;
    if (!changed) return;
    if (!banner_) {
        banner_ = true;
        ShowWindow(alerts_button_, SW_SHOW);
        layout();
    }
    alert_window_.refresh();
    tell_news();
}

// Notifies of the most serious of the reports that are news here.
void App::tell_news() {
    if (const Alert* a = alerts_.take_news(alert_window_.everywhere())) {
        notified_ = a->report.key;
        notify(*a);
    }
}

// Compares the reports with the position just looked up.
void App::place_alerts() {
    if (place_replayed_ != replaying_) return;  // left over from before
    alerts_.set_place(true, have_muni_ ? place_.code : 0, place_fix_.lat, place_fix_.lon);
    alert_window_.refresh();
    tell_news();
}

// Reports can arrive before the first position; the last one of the previous
// run is the best guess until then.
void App::restore_place() {
    const double lat = _wtof(settings_.get(L"last_lat").c_str()), lon = _wtof(settings_.get(L"last_lon").c_str());
    imdk::Municipality m;
    const bool known = (lat != 0 || lon != 0) && std::abs(lat) <= 90 && std::abs(lon) <= 180;
    alerts_.set_place(known, known && muni_.locate(lat, lon, m) ? m.code : 0, lat, lon);
}

void App::save_place() const {
    if (!have_place_ || place_replayed_) return;
    settings_.set(L"last_lat", format(L"%.4f", place_fix_.lat));
    settings_.set(L"last_lon", format(L"%.4f", place_fix_.lon));
}

// Tells JLOG at once when the place changed, and from time to time otherwise.
void App::send_place() {
    if (!Button_GetCheck(jlog_)) return;
    imdk::OperatingPlace p;
    if (!have_place_ || place_replayed_ != replaying_)
        p.state = imdk::PlaceState::Wait;
    else
        p.state = replaying_ ? imdk::PlaceState::Test : live() ? imdk::PlaceState::Live : imdk::PlaceState::Last;
    p.fix = place_fix_;
    p.has_municipality = have_muni_;
    p.municipality = place_;
    p.pota = here_pota_;
    p.sota = here_sota_;
    const std::string same = place_message(p, APP_VERSION, false);
    if (jlog_lan_) {
        lan_link_.send(place_message(p, APP_VERSION), same);
        return;
    }
    const ULONGLONG now = GetTickCount64();
    if (same == jlog_sent_ && now - jlog_tick_ < kJlogMs) return;
    jlog_sent_ = same;
    jlog_tick_ = now;
    jlog_failed_ = !jlog_link_.send(place_message(p, APP_VERSION), settings_.get(L"jlog_port", JlogLink::kDefaultPort));
}

// WSJT-X puts the grid on the air, so it never gets one from a recording,
// unless the settings file asks for that to test the connection.
void App::send_grid() {
    if (!Button_GetCheck(wsjtx_)) return;
    if (!have_place_ || place_replayed_ != replaying_ || (replaying_ && !settings_.get(L"wsjtx_replay", 0))) {
        wsjtx_link_.stop();
        return;
    }
    const std::string& grid = steady_grid_.update(place_fix_.lat, place_fix_.lon);
    if (!grid.empty()) wsjtx_link_.send(grid);
}

// For software that takes no grid from outside, such as JTDX.
void App::copy_grid() {
    if (!have_place_) return;
    const std::wstring grid = widen(imdk::grid_square(place_fix_.lat, place_fix_.lon));
    const size_t bytes = (grid.size() + 1) * sizeof(wchar_t);
    bool ok = false;
    if (OpenClipboard(wnd_)) {
        HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (void* p = memory ? GlobalLock(memory) : nullptr) {
            CopyMemory(p, grid.c_str(), bytes);
            GlobalUnlock(memory);
            EmptyClipboard();
            ok = SetClipboardData(CF_UNICODETEXT, memory) != nullptr;  // Windows owns the memory from here on
        }
        if (memory && !ok) GlobalFree(memory);
        CloseClipboard();
    }
    SetWindowTextW(copy_grid_, ok ? L"コピーしました" : L"コピーできません");
    SetTimer(wnd_, TIMER_COPIED, 2000, nullptr);
}

void App::stop_sending() {
    const std::string off = place_message(imdk::OperatingPlace{}, APP_VERSION);
    if (jlog_lan_)
        lan_link_.stop(off);
    else
        jlog_link_.send(off, settings_.get(L"jlog_port", JlogLink::kDefaultPort));
    jlog_sent_.clear();
    jlog_failed_ = false;
}

void App::start_lan() {
    if (!jlog_lan_) return;
    std::wstring device = settings_.get(L"lan_device");
    if (device.size() != 16) {
        device = widen(imdk::make_lan_device(random_bytes));
        settings_.set(L"lan_device", device);
    }
    const auto narrow = [](const std::wstring& s) {
        std::string out;
        for (wchar_t c : s) out += c < 128 ? static_cast<char>(c) : '?';
        return out;
    };
    lan_link_.start(wnd_, WM_LAN, narrow(settings_.get(L"lan_code")), narrow(device), settings_.get(L"lan_address"),
                    settings_.get(L"lan_port", imdk::kLanPort));
}

void App::choose_jlog_target() {
    JlogTarget t = {jlog_lan_, settings_.get(L"lan_code"), settings_.get(L"lan_address")};
    if (!ask_jlog_target(wnd_, inst_, theme_, t)) return;
    const bool sending = Button_GetCheck(jlog_) != 0;
    if (sending) stop_sending();  // to the old one
    jlog_lan_ = t.lan;
    settings_.set(L"jlog_lan", t.lan);
    settings_.set(L"lan_code", t.code);
    settings_.set(L"lan_address", t.address);
    if (sending) {
        start_lan();
        send_place();
    }
    InvalidateRect(wnd_, nullptr, FALSE);
}

std::wstring App::sending_text() const {
    std::wstring s = jlog_text();
    if (!Button_GetCheck(wsjtx_)) return s;
    if (replaying_ && !settings_.get(L"wsjtx_replay", 0)) return s + L"　WSJT-X へは送りません（再生中）";
    if (!have_place_ || place_replayed_ != replaying_) return s + L"　WSJT-X へは測位後に送ります";
    if (!wsjtx_link_.found()) return s + L"　WSJT-X の起動を待っています";
    if (const wchar_t* setting = wsjtx_link_.blocked_by()) return std::wstring(L"　WSJT-X の ") + setting + L" がオフです" + s;  // first, as the line can be too long
    return s + (wsjtx_link_.failed() ? L"　WSJT-X へ送れません" : L"　WSJT-X へ送信中");
}

std::wstring App::jlog_text() const {
    if (!Button_GetCheck(jlog_)) return {};
    if (!jlog_lan_) return jlog_failed_ ? L"　JLOG へ送れません" : L"　JLOG へ送信中";
    if (!lan_link_.running()) return L"　JLOG の登録コードを確かめてください";
    if (lan_link_.failed()) return L"　LAN につながっていません";
    const imdk::LanSender& s = lan_link_.sender();
    if (s.state() == imdk::LanSender::State::Searching) return L"　LAN で JLOG を探しています";
    const std::wstring name = widen(s.receiver_name());
    return (name.empty() ? L"　LAN の JLOG" : L"　" + name + L" の JLOG") + (s.delivered() ? L" へ送信中" : L" の返事を待っています");
}

void App::forget_alerts() {
    receiver_.stop();
    alerts_.clear();
    alert_window_.refresh();
    remove_notification();
}

// A Windows notification, a sound and a flashing task bar button.
void App::notify(const Alert& a) {
    const bool emergency = a.report.level == imdk::AlertLevel::Emergency;
    remove_notification();
    NOTIFYICONDATAW n = {};
    n.cbSize = sizeof n;
    n.hWnd = wnd_;
    n.uID = 1;
    n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_INFO;
    n.uCallbackMessage = WM_TRAY;
    n.hIcon = LoadIcon(nullptr, emergency ? IDI_ERROR : IDI_WARNING);
    n.dwInfoFlags = (emergency ? NIIF_ERROR : NIIF_WARNING) | NIIF_NOSOUND;
    lstrcpynW(n.szTip, L"いまどこロケーター 災危通報", ARRAYSIZE(n.szTip));
    lstrcpynW(n.szInfoTitle, (L"【" + std::wstring(alert_label(a.report)) + L"】" + widen(a.report.title)).c_str(),
              ARRAYSIZE(n.szInfoTitle));
    // Without the first line, which only repeats the title.
    std::wstring body = widen(a.report.text);
    body.erase(0, body.find(L'\n') + 1);
    for (size_t at; (at = body.find(L"\n\n")) != std::wstring::npos;) body.erase(at, 1);
    lstrcpynW(n.szInfo, body.c_str(), ARRAYSIZE(n.szInfo));
    in_tray_ = Shell_NotifyIconW(NIM_ADD, &n) != 0;

    MessageBeep(emergency ? MB_ICONERROR : MB_ICONWARNING);
    FLASHWINFO f = {sizeof f, wnd_, FLASHW_ALL | FLASHW_TIMERNOFG, emergency ? 20u : 5u, 0};
    FlashWindowEx(&f);
}

void App::remove_notification() {
    if (!in_tray_) return;
    NOTIFYICONDATAW n = {};
    n.cbSize = sizeof n;
    n.hWnd = wnd_;
    n.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &n);
    in_tray_ = false;
}

void App::look_up() {
    const double lat = place_fix_.lat, lon = place_fix_.lon;
    have_muni_ = muni_.locate(lat, lon, place_);
    here_pota_ = imdk::parks_here(spots_, parks_, lat, lon);
    here_sota_ = spots_.nearby(lat, lon, imdk::kSotaHereM, 1, imdk::kSotaMask);

    const unsigned mask = (Button_GetCheck(pota_) ? imdk::kPotaMask : 0) | (Button_GetCheck(sota_) ? imdk::kSotaMask : 0);
    rows_.clear();
    for (const imdk::Spot& s : imdk::around(spots_, parks_, lat, lon, radius_km() * 1000.0, SIZE_MAX, mask)) {
        const bool sota = s.type == imdk::kSota;
        const int deg = static_cast<int>(s.bearing_deg + 0.5) % 360;
        rows_.push_back({{sota ? L"SOTA" : L"POTA", widen(s.ref), widen(s.name),
                          s.alt_m != imdk::kAltUnknown ? format(L"%d m", s.alt_m) : L"",
                          sota ? std::to_wstring(s.points) : L"",
                          s.inside ? L"" : widen(imdk::compass_ja(s.bearing_deg)) + format(L"  %d°", deg),
                          format_place(s)}});
    }
    ListView_SetItemCountEx(list_, static_cast<int>(rows_.size()), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    InvalidateRect(list_, nullptr, FALSE);
}

std::wstring App::status_text(COLORREF& color) const {
    color = theme_.colors().wait;
    const std::wstring rate = st_.baud ? format(L"（%d bps）", st_.baud) : L"";
    switch (st_.state) {
        case LinkState::Stopped:
            color = theme_.colors().sub;
            return ports_.empty() ? L"GNSS 受信機を USB につないでください" : L"受信機を選んで「接続」を押してください";
        case LinkState::Opening:
            return L"受信機に接続しています";
        case LinkState::Detecting:
            return format(L"通信速度を調べています（%d bps）", st_.baud);
        case LinkState::Silent:
            color = theme_.colors().bad;
            return L"受信機から NMEA が届きません。ポートと速度を確かめてください" + rate;
        case LinkState::Lost:
            color = theme_.colors().bad;
            if (replaying_) return L"ファイルを開けません";
            if (st_.error == ERROR_ACCESS_DENIED || st_.error == ERROR_SHARING_VIOLATION)
                return L"このポートはほかのソフトが使用中です。空くのを待っています";
            return format(L"受信機との接続が切れています。再接続を待っています（エラー %lu）", st_.error);
        case LinkState::Finished:
            color = theme_.colors().sub;
            return L"再生が終わりました";
        case LinkState::Receiving:
            break;
    }
    std::wstring s = replaying_ ? L"再生中：" : L"";
    if (live()) {
        color = theme_.colors().good;
        s += L"測位中";
    } else {
        s += have_place_ && st_.fix_tick ? L"測位が途切れました。空の見える場所へ" : L"衛星を探しています";
    }
    if (st_.fix.satellites >= 0) s += format(L"　衛星 %d", st_.fix.satellites);
    if (st_.fix.hdop >= 0 && st_.fix.hdop < 50) s += format(L"　HDOP %.1f", st_.fix.hdop);
    if (st_.l1s_tick && GetTickCount64() - st_.l1s_tick < kL1sMs)
        s += L"　災危通報 受信中";
    else if (st_.l1s_ready)
        s += L"　災危通報 待機中";
    return s + rate;
}

void App::text(HDC dc, HFONT font, COLORREF color, RECT r, const std::wstring& s, UINT flags) {
    SelectObject(dc, font);
    SetTextColor(dc, color);
    DrawTextW(dc, s.c_str(), static_cast<int>(s.size()), &r,
              DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS | flags);
}

void App::card(HDC dc, RECT r, const wchar_t* label, const std::wstring& main, const std::wstring& sub, bool large) {
    HPEN pen = CreatePen(PS_SOLID, 1, theme_.colors().border);
    HGDIOBJ old_pen = SelectObject(dc, pen), old_brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, theme_.colors().card);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, px(10), px(10));
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    DeleteObject(pen);

    // Values from a position that is no longer current are dimmed.
    const bool now = live();
    const int x = r.left + px(14), right = r.right - px(14), main_h = px(large ? 44 : 34);
    int y = r.top + px(8);
    text(dc, font_small_, theme_.colors().sub, {x, y, right, y + px(18)}, label);
    y += px(18);
    text(dc, large ? font_big_ : font_mid_, now ? theme_.colors().text : theme_.colors().dim, {x, y, right, y + main_h}, main);
    y += main_h;
    text(dc, font_, now ? theme_.colors().sub : theme_.colors().dim, {x, y, right, y + px(24)}, sub);
}

void App::draw_banner(HDC dc) {
    const Alert* a = alerts_.top();
    const Palette& c = theme_.colors();
    COLORREF fill = c.card, ink = c.text;
    if (a && a->report.level != imdk::AlertLevel::Info && a->match != imdk::AreaMatch::Elsewhere) {
        fill = a->report.level == imdk::AlertLevel::Emergency ? c.bad : c.wait;
        ink = theme_.dark() ? c.back : c.card;
    }
    const HGDIOBJ old_pen = SelectObject(dc, GetStockObject(DC_PEN)), old_brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCPenColor(dc, fill == c.card ? c.border : fill);
    SetDCBrushColor(dc, fill);
    RoundRect(dc, banner_rect_.left, banner_rect_.top, banner_rect_.right, banner_rect_.bottom, px(10), px(10));
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    std::wstring s = L"いま受信している災危通報はありません";
    if (a) {
        s = std::wstring(L"【") + alert_label(a->report) + L"】" + widen(a->report.title);
        if (a->match != imdk::AreaMatch::Unknown) s += std::wstring(L"（現在地は") + match_label(a->match) + L"）";
        s += L"　" + a->received + L" 受信";
        if (const int others = alerts_.current_count() - 1) s += format(L"　ほか %d 件", others);
    }
    RECT r = banner_rect_;
    r.left += px(14);
    r.right -= px(130) + px(16);
    text(dc, font_, ink, r, s);
}

void App::draw(HDC dc, const RECT& client) {
    FillRect(dc, &client, theme_.back_brush());
    SetBkMode(dc, TRANSPARENT);

    COLORREF color;
    const std::wstring status = status_text(color);
    const std::wstring clock = live() ? format_jst(st_.fix) : L"";
    RECT r = status_rect_;
    HGDIOBJ old_pen = SelectObject(dc, GetStockObject(NULL_PEN)), old_brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, color);
    const int dot = px(10), cy = (r.top + r.bottom) / 2;
    Ellipse(dc, r.left + px(2), cy - dot / 2, r.left + px(2) + dot + 1, cy + dot / 2 + 1);
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    r.left += px(20);
    text(dc, font_, theme_.colors().sub, r, clock, DT_RIGHT);
    r.right -= px(200);
    text(dc, font_, color, r, status + sending_text());
    if (banner_) draw_banner(dc);

    const std::wstring dash = L"―";
    std::wstring name = dash, detail = L"測位すると、市区町村名と座標を表示します";
    std::wstring grid = dash, number = dash, number_sub, pota = dash, pota_sub, sota = dash, sota_sub;
    const wchar_t* number_label = L"JCC / JCG";
    if (have_place_) {
        const imdk::Fix& f = place_fix_;
        grid = widen(imdk::grid_square(f.lat, f.lon));
        detail = format(L"%ls %.5f°　%ls %.5f°", f.lat < 0 ? L"南緯" : L"北緯", f.lat < 0 ? -f.lat : f.lat,
                        f.lon < 0 ? L"西経" : L"東経", f.lon < 0 ? -f.lon : f.lon);
        if (f.has_alt) detail += format(L"　標高 %.0f m", f.alt_m);
        if (!live()) detail += L"　（最後に測位できた場所 " + format_jst(f) + L"）";
        if (have_muni_) {
            name = widen(place_.pref + place_.name);
            number = place_.number.empty() ? L"番号なし" : widen(place_.number);
            if (place_.kind == imdk::NumberKind::Jcc) number_label = L"JCC";
            if (place_.kind == imdk::NumberKind::Jcg) number_label = L"JCG";
            number_sub = place_.exact ? L"" : L"境界付近のため推定";
        } else if (muni_.is_open()) {
            name = L"市区町村の外（海上など）";
        }
        if (spots_.is_open()) {
            if (here_pota_.empty()) {
                pota = have_pota_ ? L"なし" : dash;
                pota_sub = have_pota_ ? L"区域内・代表点の近くにありません" : L"公園のリストがまだありません";
            } else {
                const imdk::Spot& first = here_pota_[0];
                pota = widen(first.ref);
                if (here_pota_.size() == 1) {
                    pota_sub = widen(first.name) + L"（" + format_place(first) + L"）";
                    if (first.area_changed) pota_sub = L"要確認：" + pota_sub;
                } else {
                    // Every one of them is also at the top of the list below.
                    pota += here_pota_.size() == 2 ? L" / " + widen(here_pota_[1].ref)
                                                   : format(L" ほか %d", static_cast<int>(here_pota_.size()) - 1);
                    for (const imdk::Spot& s : here_pota_) pota_sub += (pota_sub.empty() ? L"" : L"、") + widen(s.name);
                }
            }
            if (here_sota_.empty()) {
                sota = have_sota_ ? L"なし" : dash;
                sota_sub = have_sota_ ? format(L"山頂から %.0f m 以内にありません", imdk::kSotaHereM) : L"山頂のリストがまだありません";
            } else {
                sota = widen(here_sota_[0].ref);
                sota_sub = widen(here_sota_[0].name) + L"（" + format_distance(here_sota_[0].distance_m) + L"）";
            }
        }
    }
    if (!data_error_.empty()) detail = data_error_ + L" を読み込めません。" + data_dir_ + L" に置いてから起動し直してください";
    card(dc, place_rect_, L"現在地", name, detail, true);
    card(dc, grid_rect_, L"グリッドロケーター", grid, L"", false);
    card(dc, card_rect_[0], number_label, number, number_sub, false);
    card(dc, card_rect_[1], here_pota_.empty() || here_pota_[0].has_area ? L"POTA（2010 年度の区域による推定）"
                                                                : L"POTA（代表点からの推定）", pota, pota_sub, false);
    card(dc, card_rect_[2], L"SOTA（水平距離からの推定）", sota, sota_sub, false);

    std::wstring label = L"周辺の POTA / SOTA";
    if (have_place_) label += format(L"　%d 件", static_cast<int>(rows_.size()));
    text(dc, font_, theme_.colors().text, list_label_, label);
    RECT size = {};
    SelectObject(dc, font_);
    DrawTextW(dc, label.c_str(), -1, &size, DT_SINGLELINE | DT_CALCRECT | DT_NOPREFIX);
    RECT rest = list_label_;
    rest.left += size.right + px(16);
    text(dc, font_small_, !downloading_ && (download_failed_ || !have_pota_) ? theme_.colors().wait : theme_.colors().sub,
         rest, spots_text());
    text(dc, font_small_, theme_.colors().sub, footer_,
         L"v" TEXT(APP_VERSION) L"　市区町村と自然公園の区域：「国土数値情報（行政区域データ、自然公園地域データ）」（国土交通省）を加工して作成　公園と山頂：POTA、SOTA");
}

void App::paint() {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(wnd_, &ps);
    RECT c;
    GetClientRect(wnd_, &c);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, c.right, c.bottom);
    HGDIOBJ old_bmp = SelectObject(mem, bmp), old_font = SelectObject(mem, font_);
    draw(mem, c);
    BitBlt(dc, 0, 0, c.right, c.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old_font);
    SelectObject(mem, old_bmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(wnd_, &ps);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    INITCOMMONCONTROLSEX ic = {sizeof ic, ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&ic);
    App app;
    if (!app.create(inst, show)) return 1;
    // An NMEA file dropped on imadoko.exe.
    if (__argc > 1) app.replay(__wargv[1]);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (IsDialogMessageW(app.window(), &m)) continue;
        if (app.alerts() && (m.hwnd == app.alerts() || IsChild(app.alerts(), m.hwnd))) {
            if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) {
                DestroyWindow(app.alerts());
                continue;
            }
            if (IsDialogMessageW(app.alerts(), &m)) continue;
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return 0;
}
