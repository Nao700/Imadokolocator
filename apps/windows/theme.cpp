#include "theme.h"

#include <dwmapi.h>
#include <uxtheme.h>

namespace {

constexpr Palette kLight = {RGB(242, 244, 247), RGB(255, 255, 255), RGB(214, 219, 226), RGB(28, 33, 40),
                            RGB(92, 102, 115),  RGB(150, 158, 168), RGB(22, 130, 72),   RGB(178, 106, 0),
                            RGB(190, 40, 40),   RGB(255, 255, 255), RGB(229, 241, 251), RGB(204, 228, 247)};
constexpr Palette kDark = {RGB(24, 27, 32),    RGB(35, 39, 46),    RGB(66, 73, 84),    RGB(232, 235, 240),
                           RGB(168, 177, 189), RGB(118, 127, 140), RGB(88, 204, 140),  RGB(240, 176, 80),
                           RGB(255, 124, 118), RGB(45, 50, 59),    RGB(58, 65, 77),    RGB(44, 74, 110)};

int scaled(HWND w, int v) { return MulDiv(v, static_cast<int>(GetDpiForWindow(w)), 96); }

bool high_contrast() {
    HIGHCONTRASTW hc = {};
    hc.cbSize = sizeof hc;
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON);
}

bool windows_uses_dark() {
    DWORD light = 1, size = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light == 0 && !high_contrast();
}

// Dark scroll bars and drop-down lists need this uxtheme export, which has no
// name. Without it only those parts stay light.
void allow_dark_controls() {
    using GetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    using SetModeFn = int(WINAPI*)(int);
    OSVERSIONINFOW v = {};
    v.dwOSVersionInfoSize = sizeof v;
    const auto get_version = reinterpret_cast<GetVersionFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")));
    if (!get_version || get_version(&v) != 0 || v.dwBuildNumber < 18362) return;  // ordinal 135 differs before 1903
    if (HMODULE ux = GetModuleHandleW(L"uxtheme.dll")) {
        const auto set_mode =
            reinterpret_cast<SetModeFn>(reinterpret_cast<void*>(GetProcAddress(ux, MAKEINTRESOURCEA(135))));
        if (set_mode) set_mode(1);  // AllowDark: follow the Windows setting
    }
}

void box(HDC dc, RECT r, COLORREF fill, COLORREF line) {
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, line);
    const HGDIOBJ brush = SelectObject(dc, GetStockObject(DC_BRUSH)), pen = SelectObject(dc, GetStockObject(DC_PEN));
    Rectangle(dc, r.left, r.top, r.right, r.bottom);
    SelectObject(dc, pen);
    SelectObject(dc, brush);
}

void polyline(HDC dc, const POINT* p, int n, int width, COLORREF color) {
    const HPEN pen = CreatePen(PS_SOLID, width, color);
    const HGDIOBJ old = SelectObject(dc, pen);
    Polyline(dc, p, n);
    SelectObject(dc, old);
    DeleteObject(pen);
}

void fill(HDC dc, const RECT& r, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

}  // namespace

Theme::~Theme() {
    if (back_) DeleteObject(back_);
    if (control_) DeleteObject(control_);
}

const Palette& Theme::colors() const { return dark_ ? kDark : kLight; }

bool Theme::update() {
    const bool dark = windows_uses_dark();
    if (back_ && dark == dark_) return false;
    if (!back_) allow_dark_controls();
    if (back_) DeleteObject(back_);
    if (control_) DeleteObject(control_);
    dark_ = dark;
    back_ = CreateSolidBrush(colors().back);
    control_ = CreateSolidBrush(colors().control);
    return true;
}

void Theme::apply_window(HWND w) const {
    const BOOL on = dark_;
    DwmSetWindowAttribute(w, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &on, sizeof on);
}

void Theme::apply_combo(HWND w) {
    SetWindowSubclass(w, combo_proc, 1, reinterpret_cast<DWORD_PTR>(this));
    COMBOBOXINFO info = {};
    info.cbSize = sizeof info;
    if (GetComboBoxInfo(w, &info) && info.hwndList)
        SetWindowTheme(info.hwndList, dark_ ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    InvalidateRect(w, nullptr, TRUE);
}

void Theme::apply_list(HWND w) {
    SetWindowSubclass(w, list_proc, 1, reinterpret_cast<DWORD_PTR>(this));
    SetWindowSubclass(ListView_GetHeader(w), header_proc, 1, reinterpret_cast<DWORD_PTR>(this));
    SetWindowTheme(w, dark_ ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    const COLORREF back = dark_ ? colors().card : GetSysColor(COLOR_WINDOW);
    ListView_SetBkColor(w, back);
    ListView_SetTextBkColor(w, back);
    ListView_SetTextColor(w, dark_ ? colors().text : GetSysColor(COLOR_WINDOWTEXT));
    InvalidateRect(w, nullptr, TRUE);
    InvalidateRect(ListView_GetHeader(w), nullptr, TRUE);
}

LRESULT Theme::draw_button(const NMCUSTOMDRAW& cd, bool checkbox, bool on_card) const {
    if (!dark_ || cd.dwDrawStage != CDDS_PREPAINT) return CDRF_DODEFAULT;
    const HWND w = cd.hdr.hwndFrom;
    const HDC dc = cd.hdc;
    const Palette& c = colors();
    const bool disabled = (cd.uItemState & CDIS_DISABLED) != 0, hot = (cd.uItemState & CDIS_HOT) != 0,
               pressed = (cd.uItemState & CDIS_SELECTED) != 0, focus = (cd.uItemState & CDIS_FOCUS) != 0;
    RECT r = cd.rc;
    fill(dc, r, on_card ? c.card : c.back);

    wchar_t label[128] = {};
    GetWindowTextW(w, label, 128);
    UINT align = DT_CENTER;
    if (checkbox) {
        const int size = scaled(w, 14), top = (r.top + r.bottom - size) / 2;
        const RECT mark = {r.left + 1, top, r.left + 1 + size, top + size};
        const bool on = SendMessageW(w, BM_GETCHECK, 0, 0) == BST_CHECKED;
        box(dc, mark, hot ? c.control_hot : c.control, hot || focus ? c.text : c.dim);
        if (on) {
            const POINT p[] = {{mark.left + size * 3 / 14, top + size * 7 / 14},
                               {mark.left + size * 6 / 14, top + size * 10 / 14},
                               {mark.left + size * 12 / 14, top + size * 3 / 14}};
            polyline(dc, p, 3, scaled(w, 2), c.text);
        }
        r.left = mark.right + scaled(w, 5);
        align = DT_LEFT;
    } else {
        box(dc, r, pressed ? c.back : hot && !disabled ? c.control_hot : c.control, focus ? c.text : c.border);
    }
    const HGDIOBJ font = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(w, WM_GETFONT, 0, 0)));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, disabled ? c.dim : c.text);
    DrawTextW(dc, label, -1, &r, DT_SINGLELINE | DT_VCENTER | align);
    SelectObject(dc, font);
    return CDRF_SKIPDEFAULT;
}

LRESULT Theme::draw_list(NMLVCUSTOMDRAW& cd) const {
    if (!dark_) return CDRF_DODEFAULT;
    if (cd.nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    if (cd.nmcd.dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_DODEFAULT;
    // The state is asked for: uItemState is unreliable with LVS_SHOWSELALWAYS.
    const int item = static_cast<int>(cd.nmcd.dwItemSpec);
    const bool selected = ListView_GetItemState(cd.nmcd.hdr.hwndFrom, item, LVIS_SELECTED) != 0;
    cd.nmcd.uItemState &= ~(CDIS_SELECTED | CDIS_HOT);
    cd.clrText = colors().text;
    cd.clrTextBk = selected ? colors().select : colors().card;
    return CDRF_NEWFONT;
}

LRESULT Theme::draw_header(const NMCUSTOMDRAW& cd) const {
    const Palette& c = colors();
    if (cd.dwDrawStage == CDDS_PREPAINT) {
        RECT all;
        GetClientRect(cd.hdr.hwndFrom, &all);
        fill(cd.hdc, all, c.control);
        return CDRF_NOTIFYITEMDRAW;
    }
    if (cd.dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_DODEFAULT;
    wchar_t label[64] = {};
    HDITEMW item = {};
    item.mask = HDI_TEXT | HDI_FORMAT;
    item.pszText = label;
    item.cchTextMax = 64;
    Header_GetItem(cd.hdr.hwndFrom, static_cast<int>(cd.dwItemSpec), &item);
    RECT r = cd.rc;
    fill(cd.hdc, r, c.control);
    const RECT line = {r.right - 1, r.top, r.right, r.bottom};
    fill(cd.hdc, line, c.border);
    InflateRect(&r, -scaled(cd.hdr.hwndFrom, 6), 0);
    SetBkMode(cd.hdc, TRANSPARENT);
    SetTextColor(cd.hdc, c.sub);
    DrawTextW(cd.hdc, label, -1, &r,
              DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS |
                  ((item.fmt & HDF_JUSTIFYMASK) == HDF_RIGHT ? DT_RIGHT : DT_LEFT));
    return CDRF_SKIPDEFAULT;
}

LRESULT CALLBACK Theme::list_proc(HWND w, UINT m, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR self) {
    const Theme* t = reinterpret_cast<const Theme*>(self);
    if (m == WM_NOTIFY && t->dark_) {
        const NMHDR* h = reinterpret_cast<const NMHDR*>(lp);
        if (h->code == NM_CUSTOMDRAW && h->hwndFrom == ListView_GetHeader(w))
            return t->draw_header(*reinterpret_cast<const NMCUSTOMDRAW*>(lp));
    }
    if (m == WM_NCDESTROY) RemoveWindowSubclass(w, list_proc, id);
    return DefSubclassProc(w, m, wp, lp);
}

// Windows fills the part right of the last column on its own, in white.
LRESULT CALLBACK Theme::header_proc(HWND w, UINT m, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR self) {
    const Theme* t = reinterpret_cast<const Theme*>(self);
    if (m == WM_NCDESTROY) RemoveWindowSubclass(w, header_proc, id);
    const LRESULT result = DefSubclassProc(w, m, wp, lp);
    if (m == WM_PAINT && t->dark_) {
        RECT rest, last = {};
        GetClientRect(w, &rest);
        const int n = Header_GetItemCount(w);
        if (n > 0) Header_GetItemRect(w, n - 1, &last);
        rest.left = last.right;
        const HDC dc = GetDC(w);
        if (rest.left < rest.right) fill(dc, rest, t->colors().control);
        ReleaseDC(w, dc);
    }
    return result;
}

void Theme::paint_combo(HWND w) const {
    const Palette& c = colors();
    PAINTSTRUCT ps;
    const HDC dc = BeginPaint(w, &ps);
    RECT r;
    GetClientRect(w, &r);
    const bool enabled = IsWindowEnabled(w) != 0;
    box(dc, r, enabled ? c.control : c.back, GetFocus() == w ? c.text : c.border);

    const int half = scaled(w, 4), x = r.right - scaled(w, 14), y = (r.top + r.bottom) / 2 - half / 2;
    const POINT p[] = {{x - half, y}, {x, y + half}, {x + half + 1, y - 1}};
    polyline(dc, p, 3, scaled(w, 1), enabled ? c.text : c.dim);

    wchar_t label[256] = {};
    GetWindowTextW(w, label, 256);  // the selected item of a drop-down list
    r.left += scaled(w, 6);
    r.right -= scaled(w, 24);
    const HGDIOBJ font = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(w, WM_GETFONT, 0, 0)));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, enabled ? c.text : c.dim);
    DrawTextW(dc, label, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, font);
    EndPaint(w, &ps);
}

LRESULT CALLBACK Theme::combo_proc(HWND w, UINT m, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR self) {
    const Theme* t = reinterpret_cast<const Theme*>(self);
    if (m == WM_NCDESTROY) RemoveWindowSubclass(w, combo_proc, id);
    if (!t->dark_) return DefSubclassProc(w, m, wp, lp);
    if (m == WM_PAINT) {
        t->paint_combo(w);
        return 0;
    }
    if (m == WM_ERASEBKGND) return 1;
    const LRESULT result = DefSubclassProc(w, m, wp, lp);
    // The control also draws outside WM_PAINT when its state changes.
    switch (m) {
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
        case WM_ENABLE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_KEYDOWN:
        case WM_MOUSEWHEEL:
        case WM_COMMAND:
        case CB_SETCURSEL:
        case CB_SHOWDROPDOWN:
            InvalidateRect(w, nullptr, FALSE);
    }
    return result;
}
