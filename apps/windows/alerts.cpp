#include "alerts.h"

#include <commctrl.h>
#include <uxtheme.h>
#include <windowsx.h>

#include <algorithm>

namespace {
constexpr size_t kKeep = 200;
constexpr ULONGLONG kCurrentMs = 10 * 60 * 1000;
constexpr int IDC_ALERT_LIST = 100, IDC_ALERT_TEXT = 101, IDC_ALERT_ALL = 102, IDC_ALERT_MAP = 103;
}  // namespace

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

const wchar_t* alert_label(const imdk::L1sReport& r) {
    if (r.test) return L"訓練・試験";
    if (r.cancelled) return L"取消・解除";
    if (r.level == imdk::AlertLevel::Emergency) return L"緊急";
    return r.level == imdk::AlertLevel::Warning ? L"警報" : L"情報";
}

const wchar_t* match_label(imdk::AreaMatch m) {
    switch (m) {
        case imdk::AreaMatch::Here: return L"対象";
        case imdk::AreaMatch::Near: return L"周辺";
        case imdk::AreaMatch::Elsewhere: return L"対象外";
        case imdk::AreaMatch::Unknown: break;
    }
    return L"―";
}

bool AlertLog::set_place(bool known, uint32_t municipality, double lat, double lon) {
    place_known_ = known;
    municipality_ = municipality;
    lat_ = lat;
    lon_ = lon;
    bool changed = false;
    for (Alert& a : alerts_) {
        const imdk::AreaMatch m = known ? match_area(a.report, municipality, lat, lon) : imdk::AreaMatch::Unknown;
        changed |= m != a.match;
        a.match = m;
    }
    return changed;
}

const Alert* AlertLog::take_news(bool everywhere) {
    const Alert* best = nullptr;
    for (Alert& a : alerts_) {
        if (a.notified || a.report.level == imdk::AlertLevel::Info || !current(a)) continue;
        if (a.match == imdk::AreaMatch::Elsewhere && !everywhere) continue;
        a.notified = true;
        if (!best || a.report.level > best->report.level) best = &a;
    }
    return best;
}

AlertLog::Added AlertLog::add(const imdk::L1sReport& r) {
    const ULONGLONG now = GetTickCount64();
    for (Alert& a : alerts_) {
        if (a.report.key != r.key) continue;
        a.last_tick = now;
        a.superseded = false;
        // Pages may arrive again in any order; the longest text is the most complete.
        if (r.text == a.report.text || r.text.size() < a.report.text.size()) return Added::Known;
        a.report = r;
        return Added::Changed;
    }
    if (r.cancelled && !r.test)
        for (Alert& a : alerts_)
            if (a.report.kind == r.kind && !a.report.test) a.superseded = true;
    Alert a;
    a.report = r;
    a.last_tick = now;
    if (place_known_) a.match = match_area(r, municipality_, lat_, lon_);
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t b[32];
    wsprintfW(b, L"%d/%d %02d:%02d", t.wMonth, t.wDay, t.wHour, t.wMinute);
    a.received = b;
    alerts_.insert(alerts_.begin(), a);
    if (alerts_.size() > kKeep) alerts_.pop_back();
    return Added::New;
}

bool AlertLog::current(const Alert& a) { return !a.superseded && GetTickCount64() - a.last_tick < kCurrentMs; }

const Alert* AlertLog::top() const {
    const Alert* best = nullptr;
    const auto rank = [](const Alert& a) {
        return static_cast<int>(a.report.level) + (a.match == imdk::AreaMatch::Elsewhere ? 0 : 10);
    };
    for (const Alert& a : alerts_)
        if (current(a) && (!best || rank(a) > rank(*best))) best = &a;
    return best;
}

int AlertLog::current_count() const {
    return static_cast<int>(std::count_if(alerts_.begin(), alerts_.end(), current));
}

LRESULT CALLBACK AlertWindow::proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_NCCREATE) {
        AlertWindow* self = static_cast<AlertWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->wnd_ = w;
        SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    AlertWindow* self = reinterpret_cast<AlertWindow*>(GetWindowLongPtrW(w, GWLP_USERDATA));
    return self ? self->handle(m, wp, lp) : DefWindowProcW(w, m, wp, lp);
}

void AlertWindow::show(HWND owner, HINSTANCE inst, const Alert* select) {
    if (select)
        selected_ = select->report.key;
    else if (!log_.all().empty())
        selected_ = log_.all()[0].report.key;
    if (!wnd_) {
        inst_ = inst;
        dpi_ = GetDpiForWindow(owner);
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = proc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hIcon = LoadIcon(nullptr, IDI_WARNING);
        wc.lpszClassName = L"ImadokoAlerts";
        RegisterClassExW(&wc);  // fails harmlessly the second time
        if (!CreateWindowExW(0, wc.lpszClassName, L"災危通報 - いまどこロケーター", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                             CW_USEDEFAULT, CW_USEDEFAULT, px(1040), px(660), nullptr, nullptr, inst, this))
            return;
    }
    refresh();
    ShowWindow(wnd_, IsIconic(wnd_) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(wnd_);
    ListView_EnsureVisible(list_, ListView_GetNextItem(list_, -1, LVNI_SELECTED), FALSE);
    SetFocus(list_);
}

void AlertWindow::create_children() {
    const DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
    list_ = CreateWindowExW(0, WC_LISTVIEWW, L"",
                            style | WS_BORDER | LVS_REPORT | LVS_OWNERDATA | LVS_SINGLESEL | LVS_SHOWSELALWAYS, 0, 0, 10,
                            10, wnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_ALERT_LIST)), inst_, nullptr);
    ListView_SetExtendedListViewStyle(list_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    const wchar_t* const titles[] = {L"受信", L"区分", L"現在地", L"内容"};
    for (int i = 0; i < 4; ++i) {
        LVCOLUMNW c = {};
        c.mask = LVCF_TEXT | LVCF_WIDTH;
        c.cx = 50;
        c.pszText = const_cast<wchar_t*>(titles[i]);
        ListView_InsertColumn(list_, i, &c);
    }
    text_ = CreateWindowExW(0, L"EDIT", L"", style | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY, 0, 0, 10, 10,
                            wnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_ALERT_TEXT)), inst_, nullptr);
    check_ = CreateWindowExW(0, L"BUTTON", L"現在地が対象外の通報も通知する", style | BS_AUTOCHECKBOX, 0, 0, 10, 10, wnd_,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_ALERT_ALL)), inst_, nullptr);
    Button_SetCheck(check_, everywhere_);
    map_wnd_ = map_.create(wnd_, inst_, IDC_ALERT_MAP);
    make_font();
    apply_theme();
}

void AlertWindow::make_font() {
    if (font_) DeleteObject(font_);
    font_ = CreateFontW(-px(15), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                        L"Yu Gothic UI");
    for (HWND w : {list_, text_, check_}) SendMessageW(w, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    SendMessageW(text_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(px(10), px(10)));
    map_.set_font(font_, dpi_);
}

void AlertWindow::apply_theme() {
    if (!wnd_) return;
    theme_.apply_window(wnd_);
    theme_.apply_list(list_);
    SetWindowTheme(text_, theme_.dark() ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    RedrawWindow(wnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

void AlertWindow::layout() {
    RECT c;
    GetClientRect(wnd_, &c);
    const int m = px(12), gap = px(8), h = px(24), bottom = c.bottom - m;
    const int w = std::max(px(380), static_cast<int>(c.right) * 2 / 5), x = m + w + gap;
    const int list_h = (bottom - h - gap - m) * 2 / 5, text_y = m + list_h + gap;
    MoveWindow(list_, m, m, w, list_h, TRUE);
    MoveWindow(text_, m, text_y, w, std::max(px(40), bottom - h - gap - text_y), TRUE);
    MoveWindow(check_, m, bottom - h, w, h, TRUE);
    MoveWindow(map_wnd_, x, m, std::max(px(100), static_cast<int>(c.right) - m - x), bottom - m, TRUE);
    const int fixed[] = {98, 84, 62};
    int rest = w - px(4) - GetSystemMetricsForDpi(SM_CXVSCROLL, dpi_);
    for (int i = 0; i < 3; ++i) {
        ListView_SetColumnWidth(list_, i, px(fixed[i]));
        rest -= px(fixed[i]);
    }
    ListView_SetColumnWidth(list_, 3, std::max(px(100), rest));
}

void AlertWindow::refresh() {
    if (!wnd_) return;
    const std::vector<Alert>& all = log_.all();
    ListView_SetItemCountEx(list_, static_cast<int>(all.size()), LVSICF_NOSCROLL);
    // New reports push the selected one down.
    const std::string key = selected_;
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i].report.key != key) continue;
        const int row = static_cast<int>(i);
        if (ListView_GetNextItem(list_, -1, LVNI_SELECTED) != row) {
            ListView_SetItemState(list_, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
            ListView_EnsureVisible(list_, row, FALSE);
        }
    }
    selected_ = key;
    InvalidateRect(list_, nullptr, FALSE);
    map_.set_place(log_.place_known(), log_.lat(), log_.lon());
    show_selected();
}

void AlertWindow::show_selected() {
    std::wstring s;
    const Alert* selected = nullptr;
    for (const Alert& a : log_.all())
        if (a.report.key == selected_) selected = &a;
    map_.show(selected ? &selected->report : nullptr, selected ? selected->match : imdk::AreaMatch::Unknown);
    if (selected) {
        const Alert& a = *selected;
        for (wchar_t c : widen(a.report.text)) s += c == L'\n' ? std::wstring(L"\r\n") : std::wstring(1, c);
    }
    if (s == shown_) return;  // keeps the scroll position
    shown_ = s;
    SetWindowTextW(text_, s.c_str());
}

LRESULT AlertWindow::handle(UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_CREATE:
            create_children();
            return 0;
        case WM_SIZE:
            layout();
            return 0;
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {px(720), px(400)};
            return 0;
        case WM_DPICHANGED: {
            dpi_ = HIWORD(wp);
            make_font();
            const RECT* r = reinterpret_cast<const RECT*>(lp);
            SetWindowPos(wnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            layout();
            return 0;
        }
        case WM_ERASEBKGND: {
            RECT c;
            GetClientRect(wnd_, &c);
            FillRect(reinterpret_cast<HDC>(wp), &c, theme_.back_brush());
            return 1;
        }
        case WM_COMMAND:
            if (LOWORD(wp) == IDC_ALERT_ALL && HIWORD(wp) == BN_CLICKED) everywhere_ = Button_GetCheck(check_) != 0;
            return 0;
        case WM_CTLCOLORSTATIC:  // a read-only text box counts as static, and a check box too
            if (reinterpret_cast<HWND>(lp) == check_) {
                SetBkColor(reinterpret_cast<HDC>(wp), theme_.colors().back);
                SetTextColor(reinterpret_cast<HDC>(wp), theme_.colors().text);
                return reinterpret_cast<LRESULT>(theme_.back_brush());
            }
            SetBkColor(reinterpret_cast<HDC>(wp), theme_.dark() ? theme_.colors().control : RGB(255, 255, 255));
            SetTextColor(reinterpret_cast<HDC>(wp), theme_.colors().text);
            return reinterpret_cast<LRESULT>(theme_.control_brush());
        case WM_NOTIFY: {
            const NMHDR* h = reinterpret_cast<NMHDR*>(lp);
            if (h->idFrom == IDC_ALERT_ALL && h->code == NM_CUSTOMDRAW)
                return theme_.draw_button(*reinterpret_cast<NMCUSTOMDRAW*>(lp), true);
            if (h->idFrom != IDC_ALERT_LIST) return 0;
            const std::vector<Alert>& all = log_.all();
            if (h->code == NM_CUSTOMDRAW) return theme_.draw_list(*reinterpret_cast<NMLVCUSTOMDRAW*>(lp));
            if (h->code == LVN_GETDISPINFOW) {
                LVITEMW& it = reinterpret_cast<NMLVDISPINFOW*>(lp)->item;
                if (!(it.mask & LVIF_TEXT) || it.iItem < 0 || it.iItem >= static_cast<int>(all.size())) return 0;
                const Alert& a = all[static_cast<size_t>(it.iItem)];
                const std::wstring s = it.iSubItem == 0   ? a.received
                                       : it.iSubItem == 1 ? std::wstring(alert_label(a.report))
                                       : it.iSubItem == 2 ? std::wstring(match_label(a.match))
                                                          : widen(a.report.title);
                lstrcpynW(it.pszText, s.c_str(), it.cchTextMax);
            }
            if (h->code == LVN_ITEMCHANGED) {
                const int row = ListView_GetNextItem(list_, -1, LVNI_SELECTED);
                if (row >= 0 && row < static_cast<int>(all.size())) {
                    selected_ = all[static_cast<size_t>(row)].report.key;
                    show_selected();
                }
            }
            return 0;
        }
        case WM_NCDESTROY:
            SetWindowLongPtrW(wnd_, GWLP_USERDATA, 0);
            wnd_ = list_ = text_ = check_ = map_wnd_ = nullptr;
            shown_.clear();
            return 0;
    }
    return DefWindowProcW(wnd_, m, wp, lp);
}
