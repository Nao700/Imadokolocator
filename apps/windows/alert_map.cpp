#include "alert_map.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "imdk/geo.h"
#include "resource.h"

namespace {

constexpr double kMinSpan = 0.3, kMaxSpan = 90;
constexpr const wchar_t* kButtons[] = {L"＋", L"－", L"対象", L"日本"};
enum Symbol { kPlace, kHypocenter, kTyphoon, kVolcano };

COLORREF mix(COLORREF a, COLORREF b, int percent_b) {
    const auto part = [&](int x, int y) { return (x * (100 - percent_b) + y * percent_b) / 100; };
    return RGB(part(GetRValue(a), GetRValue(b)), part(GetGValue(a), GetGValue(b)), part(GetBValue(a), GetBValue(b)));
}

struct MapColors {
    COLORREF sea, land, abroad, border, place;
};
constexpr MapColors kLight = {RGB(214, 228, 240), RGB(252, 252, 249), RGB(234, 236, 235),
                              RGB(168, 176, 184), RGB(26, 104, 214)};
constexpr MapColors kDark = {RGB(22, 30, 42), RGB(66, 72, 82), RGB(44, 49, 57),
                             RGB(104, 112, 124), RGB(96, 165, 250)};

}  // namespace

AlertMap::~AlertMap() {
    if (small_) DeleteObject(small_);
}

AlertMap::Point AlertMap::project(double lat, double lon) {
    const double a = std::clamp(lat, -80.0, 80.0) * imdk::kPi / 180;
    return {lon, std::log(std::tan(imdk::kPi / 4 + a / 2)) * 180 / imdk::kPi};
}

AlertMap::Shape AlertMap::convert(const imdk::MapShape& s) {
    Shape out;
    out.closed = s.closed;
    for (const imdk::MapRing& r : s.rings) {
        Ring ring = {project(r.min_lat, r.min_lon), project(r.max_lat, r.max_lon), {}};
        ring.points.reserve(r.points.size());
        for (const imdk::GeoPoint& p : r.points) ring.points.push_back(project(p.lat, p.lon));
        out.rings.push_back(std::move(ring));
    }
    return out;
}

void AlertMap::load() {
    if (map_.is_open()) return;
    const HMODULE self = GetModuleHandleW(nullptr);
    const HRSRC r = FindResourceW(self, MAKEINTRESOURCEW(IDR_L1S_MAP), MAKEINTRESOURCEW(10));  // RT_RCDATA
    const HGLOBAL g = r ? LoadResource(self, r) : nullptr;
    if (!g) return;
    source_ = imdk::MemorySource(LockResource(g), SizeofResource(self, r));
    if (!map_.open(source_)) return;
    imdk::MapShape s;
    if (map_.land(s)) land_ = convert(s);
    for (uint32_t p = 1; p <= 47; ++p)
        if (map_.area({imdk::AreaKind::Prefecture, p}, s)) prefectures_.push_back(convert(s));
}

HWND AlertMap::create(HWND parent, HINSTANCE inst, int id) {
    load();
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof wc;
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_SIZEALL);
    wc.lpszClassName = L"ImadokoAlertMap";
    RegisterClassExW(&wc);  // fails harmlessly the second time
    return CreateWindowExW(0, wc.lpszClassName, L"対象地域の地図", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 10, 10, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, this);
}

void AlertMap::set_font(HFONT font, UINT dpi) {
    font_ = font;
    dpi_ = dpi;
    if (small_) DeleteObject(small_);
    small_ = CreateFontW(-px(12), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                         L"Yu Gothic UI");
    if (wnd_) InvalidateRect(wnd_, nullptr, FALSE);
}

void AlertMap::show(const imdk::L1sReport* r, imdk::AreaMatch match) {
    const bool other = shown_ != (r != nullptr) || (r && r->key != key_);
    shown_ = r != nullptr;
    match_ = match;
    if (other) {
        key_ = r ? r->key : std::string();
        report_ = r ? *r : imdk::L1sReport();
        report_.text.clear();
        areas_.clear();
        for (const imdk::AlertArea& a : report_.areas) {
            imdk::MapShape s;
            if (!map_.area(a, s)) continue;
            areas_.push_back(convert(s));
            areas_.back().partial = a.kind == imdk::AreaKind::InPrefecture;
            areas_.back().sea = a.kind == imdk::AreaKind::Marine;
        }
        if (report_.point == imdk::AlertPoint::Ellipse) {
            Shape s;
            Ring ring;
            const double az = report_.azimuth_deg * imdk::kPi / 180, km = 180 / imdk::kPi / (imdk::kEarthRadiusM / 1000);
            for (int i = 0; i < 72; ++i) {
                const double t = i * imdk::kPi / 36;
                const double along = report_.major_km * std::cos(t), across = report_.minor_km * std::sin(t);
                const double north = along * std::cos(az) - across * std::sin(az);
                const double east = along * std::sin(az) + across * std::cos(az);
                const Point p = project(report_.lat + north * km,
                                        report_.lon + east * km / std::max(0.1, std::cos(report_.lat * imdk::kPi / 180)));
                if (i == 0) ring.min = ring.max = p;
                ring.min = {std::min(ring.min.x, p.x), std::min(ring.min.y, p.y)};
                ring.max = {std::max(ring.max.x, p.x), std::max(ring.max.y, p.y)};
                ring.points.push_back(p);
            }
            s.rings.push_back(std::move(ring));
            areas_.push_back(std::move(s));
        }
        fit();
    }
    if (wnd_) InvalidateRect(wnd_, nullptr, FALSE);
}

void AlertMap::set_place(bool known, double lat, double lon) {
    if (known == place_known_ && lat == lat_ && lon == lon_) return;
    place_known_ = known;
    lat_ = lat;
    lon_ = lon;
    if (wnd_) InvalidateRect(wnd_, nullptr, FALSE);
}

// ---- the view ----

void AlertMap::fit_box(Point min, Point max, double least) {
    RECT c = {0, 0, 1, 1};
    if (wnd_) GetClientRect(wnd_, &c);
    const double w = std::max<double>(c.right, 1), h = std::max<double>(c.bottom, 1), side = std::min(w, h);
    center_ = {(min.x + max.x) / 2, (min.y + max.y) / 2};
    span_ = std::clamp(1.25 * std::max((max.x - min.x) * side / w, (max.y - min.y) * side / h), least, kMaxSpan);
    moved_ = false;
}

void AlertMap::fit_japan() { fit_box(project(26, 127), project(45.6, 146), 1); }

// All of the area, and the current position when it is concerned.
void AlertMap::fit() {
    bool any = false;
    Point min = {}, max = {};
    const auto add = [&](Point a, Point b) {
        min = any ? Point{std::min(min.x, a.x), std::min(min.y, a.y)} : a;
        max = any ? Point{std::max(max.x, b.x), std::max(max.y, b.y)} : b;
        any = true;
    };
    for (const Shape& s : areas_) {
        const auto size = [](const Ring& r) { return (r.max.x - r.min.x) * (r.max.y - r.min.y); };
        double largest = 0;
        for (const Ring& r : s.rings) largest = std::max(largest, size(r));
        // Small far islands, such as those of Tokyo, would shrink the rest.
        for (const Ring& r : s.rings)
            if (!s.closed || size(r) >= largest * 0.03) add(r.min, r.max);
    }
    if (report_.point != imdk::AlertPoint::None) {
        const Point p = project(report_.lat, report_.lon);
        add(p, p);
    }
    if (!any) {
        fit_japan();
        return;
    }
    if (place_known_ && match_ >= imdk::AreaMatch::Near) {
        const Point p = project(lat_, lon_);
        add(p, p);
    }
    // Enough around a point or a small town to see where it is.
    fit_box(min, max, report_.point == imdk::AlertPoint::Typhoon ? 25 : 4);
}

void AlertMap::zoom(double factor, POINT at) {
    RECT c;
    GetClientRect(wnd_, &c);
    const double side = std::max<LONG>(1, std::min(c.right, c.bottom)), dx = at.x - c.right / 2.0, dy = c.bottom / 2.0 - at.y;
    const double before = span_;
    span_ = std::clamp(span_ * factor, kMinSpan, kMaxSpan);
    // The place under the cursor stays there.
    center_.x += dx * (before - span_) / side;
    center_.y += dy * (before - span_) / side;
    moved_ = true;
    InvalidateRect(wnd_, nullptr, FALSE);
}

RECT AlertMap::button_rect(int i) const {
    RECT c;
    GetClientRect(wnd_, &c);
    const int w = px(44), h = px(28), right = c.right - px(8), top = px(8) + i * (h + px(4));
    return {right - w, top, right, top + h};
}

int AlertMap::button_at(POINT p) const {
    for (int i = 0; i < static_cast<int>(ARRAYSIZE(kButtons)); ++i) {
        const RECT r = button_rect(i);
        if (PtInRect(&r, p)) return i;
    }
    return -1;
}

void AlertMap::press(int button) {
    RECT c;
    GetClientRect(wnd_, &c);
    const POINT middle = {c.right / 2, c.bottom / 2};
    switch (button) {
        case 0: zoom(0.67, middle); break;
        case 1: zoom(1.5, middle); break;
        case 2: fit(); break;
        case 3:
            fit_japan();
            moved_ = true;
            break;
    }
    InvalidateRect(wnd_, nullptr, FALSE);
}

// ---- drawing ----

COLORREF AlertMap::alert_color() const {
    if (report_.level == imdk::AlertLevel::Emergency) return theme_.colors().bad;
    if (report_.level == imdk::AlertLevel::Warning) return theme_.colors().wait;
    return theme_.dark() ? RGB(120, 150, 200) : RGB(80, 110, 170);
}

POINT AlertMap::place(const Canvas& c, Point p) const {
    return {static_cast<LONG>(std::lround(c.width / 2.0 + (p.x - center_.x) * c.scale)),
            static_cast<LONG>(std::lround(c.height / 2.0 - (p.y - center_.y) * c.scale))};
}

void AlertMap::draw_shape(const Canvas& c, const Shape& s, COLORREF fill, COLORREF line, int width) const {
    std::vector<POINT> points;
    std::vector<int> counts;
    for (const Ring& r : s.rings) {
        const POINT a = place(c, r.min), b = place(c, r.max);
        if (b.x < -width || a.x > c.width + width || a.y < -width || b.y > c.height + width) continue;
        const size_t first = points.size();
        for (const Point& p : r.points) {
            const POINT q = place(c, p);
            if (points.size() > first && q.x == points.back().x && q.y == points.back().y) continue;
            points.push_back(q);
        }
        // GDI wants two points or more; a dot stays visible as one.
        while (points.size() - first < 2) points.push_back({points.back().x + 1, points.back().y});
        counts.push_back(static_cast<int>(points.size() - first));
    }
    if (counts.empty()) return;
    const HPEN pen = width ? CreatePen(PS_SOLID, width, line) : static_cast<HPEN>(GetStockObject(NULL_PEN));
    const HGDIOBJ old_pen = SelectObject(c.dc, pen), old_brush = SelectObject(c.dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(c.dc, fill);
    if (s.closed) {
        PolyPolygon(c.dc, points.data(), counts.data(), static_cast<int>(counts.size()));
    } else {
        const std::vector<DWORD> n(counts.begin(), counts.end());
        PolyPolyline(c.dc, points.data(), n.data(), static_cast<DWORD>(n.size()));
    }
    SelectObject(c.dc, old_brush);
    SelectObject(c.dc, old_pen);
    if (width) DeleteObject(pen);
}

void AlertMap::draw_symbol(const Canvas& c, POINT at, int symbol) const {
    const MapColors& m = theme_.dark() ? kDark : kLight;
    const COLORREF white = RGB(255, 255, 255), color = symbol == kPlace ? m.place : alert_color();
    const auto stroke = [&](COLORREF line, double width, const auto& draw) {
        const HPEN pen = CreatePen(PS_SOLID, std::max(1, c.px(width)), line);
        const HGDIOBJ old = SelectObject(c.dc, pen);
        draw();
        SelectObject(c.dc, old);
        DeleteObject(pen);
    };
    const HGDIOBJ old_brush = SelectObject(c.dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(c.dc, color);
    const auto circle = [&](double radius) {
        const int r = c.px(radius);
        Ellipse(c.dc, at.x - r, at.y - r, at.x + r + 1, at.y + r + 1);
    };
    if (symbol == kPlace) stroke(white, 2, [&] { circle(6); });
    if (symbol == kTyphoon) {
        stroke(white, 2, [&] { circle(8); });
        SetDCBrushColor(c.dc, white);
        stroke(white, 1, [&] { circle(2.5); });
    }
    if (symbol == kVolcano) {
        const int r = c.px(9);
        const POINT p[] = {{at.x, at.y - r}, {at.x + r, at.y + r * 2 / 3}, {at.x - r, at.y + r * 2 / 3}};
        stroke(white, 2, [&] { Polygon(c.dc, p, 3); });
    }
    if (symbol == kHypocenter) {
        const int r = c.px(8);
        const auto cross = [&] {
            MoveToEx(c.dc, at.x - r, at.y - r, nullptr);
            LineTo(c.dc, at.x + r, at.y + r);
            MoveToEx(c.dc, at.x + r, at.y - r, nullptr);
            LineTo(c.dc, at.x - r, at.y + r);
        };
        stroke(white, 7, cross);
        stroke(color, 4, cross);
    }
    SelectObject(c.dc, old_brush);
}

void AlertMap::draw_map(const Canvas& c) const {
    const MapColors& m = theme_.dark() ? kDark : kLight;
    const RECT all = {0, 0, c.width, c.height};
    SetDCBrushColor(c.dc, m.sea);
    FillRect(c.dc, &all, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    const COLORREF alert = alert_color();
    const int thin = std::max(1, c.px(0.7));

    for (const Shape& s : areas_)
        if (s.sea) draw_shape(c, s, mix(m.sea, alert, 50), alert, c.px(1.5));
    draw_shape(c, land_, m.abroad, m.border, thin);
    for (const Shape& s : prefectures_) draw_shape(c, s, m.land, m.border, thin);
    for (const Shape& s : areas_)
        if (!s.sea && s.closed) draw_shape(c, s, mix(m.land, alert, s.partial ? 35 : 65), alert, c.px(1));
    for (const Shape& s : areas_)
        if (!s.closed) {
            draw_shape(c, s, 0, RGB(255, 255, 255), c.px(6));
            draw_shape(c, s, 0, alert, c.px(4));
        }

    const POINT at = place(c, project(report_.lat, report_.lon));
    if (report_.point == imdk::AlertPoint::Hypocenter) draw_symbol(c, at, kHypocenter);
    if (report_.point == imdk::AlertPoint::Typhoon) draw_symbol(c, at, kTyphoon);
    if (report_.point == imdk::AlertPoint::Volcano) draw_symbol(c, at, kVolcano);
    if (place_known_) draw_symbol(c, place(c, project(lat_, lon_)), kPlace);
}

void AlertMap::draw_labels(HDC dc, const RECT& client) const {
    const Palette& p = theme_.colors();
    const HGDIOBJ old_pen = SelectObject(dc, GetStockObject(DC_PEN)), old_brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    const HGDIOBJ old_font = SelectObject(dc, small_);
    SetBkMode(dc, TRANSPARENT);
    const auto box = [&](const RECT& r) {
        SetDCPenColor(dc, p.border);
        SetDCBrushColor(dc, p.card);
        RoundRect(dc, r.left, r.top, r.right, r.bottom, px(6), px(6));
    };
    const auto width = [&](const wchar_t* s) {
        SIZE size;
        GetTextExtentPoint32W(dc, s, lstrlenW(s), &size);
        return static_cast<int>(size.cx);
    };

    SetTextColor(dc, p.text);
    for (int i = 0; i < static_cast<int>(ARRAYSIZE(kButtons)); ++i) {
        RECT r = button_rect(i);
        box(r);
        DrawTextW(dc, kButtons[i], -1, &r, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
    }

    // The legend has only what is on the map.
    struct Entry {
        int symbol;  // -1: a swatch
        bool partial;
        const wchar_t* text;
    };
    std::vector<Entry> entries;
    const auto has = [this](bool partial) {
        return std::any_of(areas_.begin(), areas_.end(), [&](const Shape& s) { return s.partial == partial; });
    };
    if (has(false)) entries.push_back({-1, false, L"対象の地域"});
    if (has(true)) entries.push_back({-1, true, L"対象を含む都道府県"});
    if (report_.point == imdk::AlertPoint::Hypocenter) entries.push_back({kHypocenter, false, L"震源"});
    if (report_.point == imdk::AlertPoint::Typhoon) entries.push_back({kTyphoon, false, L"台風の中心"});
    if (report_.point == imdk::AlertPoint::Volcano) entries.push_back({kVolcano, false, L"火山"});
    const bool nothing = shown_ && entries.empty();
    if (place_known_) entries.push_back({kPlace, false, L"現在地"});

    const int row = px(22), icon = px(28), foot = px(20);
    int w = 0;
    for (const Entry& e : entries) w = std::max(w, icon + width(e.text) + px(10));
    const int h = static_cast<int>(entries.size()) * row + px(8);
    if (!entries.empty()) {
        const RECT r = {px(8), client.bottom - foot - px(4) - h, px(8) + w, client.bottom - foot - px(4)};
        box(r);
        const Canvas c = {dc, client.right, client.bottom, 1, dpi_ * 0.75};
        int y = r.top + px(4);
        for (const Entry& e : entries) {
            const int middle = y + row / 2, x = r.left + icon / 2;
            if (e.symbol >= 0) {
                draw_symbol(c, {x, middle}, e.symbol);
            } else {
                const COLORREF alert = alert_color(), land = (theme_.dark() ? kDark : kLight).land;
                SetDCPenColor(dc, alert);
                SetDCBrushColor(dc, mix(land, alert, e.partial ? 35 : 65));
                Rectangle(dc, x - px(7), middle - px(5), x + px(7), middle + px(5));
            }
            RECT t = {r.left + icon, y, r.right, y + row};
            DrawTextW(dc, e.text, -1, &t, DT_SINGLELINE | DT_VCENTER);
            y += row;
        }
    }
    if (nothing || !map_.is_open()) {
        const wchar_t* s = map_.is_open() ? L"この通報に地図で示せる地域はありません" : L"地図を読み込めません";
        RECT r = {px(8), px(8), px(8) + width(s) + px(20), px(36)};
        box(r);
        DrawTextW(dc, s, -1, &r, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
    }

    SetDCBrushColor(dc, p.card);
    RECT r = {0, client.bottom - foot, client.right, client.bottom};
    FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SetTextColor(dc, p.sub);
    r.left += px(8);
    DrawTextW(dc, L"「予報区等GISデータ」（気象庁）を加工して作成　／　Natural Earth", -1, &r,
              DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    SelectObject(dc, old_font);
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
}

void AlertMap::paint() {
    PAINTSTRUCT ps;
    const HDC dc = BeginPaint(wnd_, &ps);
    RECT client;
    GetClientRect(wnd_, &client);
    const int w = std::max<int>(client.right, 1), h = std::max<int>(client.bottom, 1);
    // GDI has no smooth lines, so the map is drawn at twice the size. Not
    // while it is being moved, which has to be quick.
    const int k = dragging_ || w * h > 4000000 ? 1 : 2;
    const HDC big = CreateCompatibleDC(dc), mem = CreateCompatibleDC(dc);
    const HBITMAP big_bmp = CreateCompatibleBitmap(dc, w * k, h * k), bmp = CreateCompatibleBitmap(dc, w, h);
    const HGDIOBJ old_big = SelectObject(big, big_bmp), old_bmp = SelectObject(mem, bmp);
    draw_map({big, w * k, h * k, std::min(w, h) * k / span_, static_cast<double>(dpi_) * k});
    SetStretchBltMode(mem, k > 1 ? HALFTONE : COLORONCOLOR);
    SetBrushOrgEx(mem, 0, 0, nullptr);
    StretchBlt(mem, 0, 0, w, h, big, 0, 0, w * k, h * k, SRCCOPY);
    draw_labels(mem, client);
    const HBRUSH frame = CreateSolidBrush(GetFocus() == wnd_ ? theme_.colors().sub : theme_.colors().border);
    FrameRect(mem, &client, frame);
    DeleteObject(frame);
    BitBlt(dc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(big, old_big);
    SelectObject(mem, old_bmp);
    DeleteObject(big_bmp);
    DeleteObject(bmp);
    DeleteDC(big);
    DeleteDC(mem);
    EndPaint(wnd_, &ps);
}

// ---- the window ----

LRESULT CALLBACK AlertMap::proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_NCCREATE) {
        AlertMap* self = static_cast<AlertMap*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->wnd_ = w;
        SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    AlertMap* self = reinterpret_cast<AlertMap*>(GetWindowLongPtrW(w, GWLP_USERDATA));
    return self ? self->handle(m, wp, lp) : DefWindowProcW(w, m, wp, lp);
}

LRESULT AlertMap::handle(UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
        case WM_PAINT:
            paint();
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            if (!moved_) fit();
            InvalidateRect(wnd_, nullptr, FALSE);
            return 0;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            InvalidateRect(wnd_, nullptr, FALSE);
            return 0;
        case WM_GETDLGCODE:
            return DLGC_WANTARROWS;
        case WM_KEYDOWN: {
            const double step = span_ / 8;
            switch (wp) {
                case VK_LEFT: center_.x -= step; break;
                case VK_RIGHT: center_.x += step; break;
                case VK_UP: center_.y += step; break;
                case VK_DOWN: center_.y -= step; break;
                case VK_ADD:
                case VK_OEM_PLUS: press(0); return 0;
                case VK_SUBTRACT:
                case VK_OEM_MINUS: press(1); return 0;
                case VK_HOME: press(2); return 0;
                default: return DefWindowProcW(wnd_, m, wp, lp);
            }
            moved_ = true;
            InvalidateRect(wnd_, nullptr, FALSE);
            return 0;
        }
        case WM_SETCURSOR: {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(wnd_, &p);
            if (LOWORD(lp) != HTCLIENT || button_at(p) < 0) break;
            SetCursor(LoadCursor(nullptr, IDC_ARROW));
            return TRUE;
        }
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK: {
            SetFocus(wnd_);
            const POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            const int button = button_at(p);
            if (button >= 0) {
                press(button);
            } else if (m == WM_LBUTTONDBLCLK) {
                zoom(0.5, p);
            } else {
                dragging_ = true;
                drag_ = p;
                SetCapture(wnd_);
            }
            return 0;
        }
        case WM_MOUSEMOVE:
            if (dragging_) {
                RECT c;
                GetClientRect(wnd_, &c);
                const double scale = std::max<LONG>(1, std::min(c.right, c.bottom)) / span_;
                const POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                if (p.x == drag_.x && p.y == drag_.y) return 0;
                center_.x = std::clamp(center_.x - (p.x - drag_.x) / scale, 90.0, 185.0);
                center_.y = std::clamp(center_.y + (p.y - drag_.y) / scale, -10.0, 85.0);
                drag_ = p;
                moved_ = true;
                InvalidateRect(wnd_, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONUP:
            if (dragging_) ReleaseCapture();
            return 0;
        case WM_CAPTURECHANGED:
            dragging_ = false;
            InvalidateRect(wnd_, nullptr, FALSE);
            return 0;
        case WM_MOUSEWHEEL: {
            POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(wnd_, &p);
            zoom(std::pow(0.8, GET_WHEEL_DELTA_WPARAM(wp) / static_cast<double>(WHEEL_DELTA)), p);
            return 0;
        }
        case WM_NCDESTROY:
            SetWindowLongPtrW(wnd_, GWLP_USERDATA, 0);
            wnd_ = nullptr;
            dragging_ = false;
            return 0;
    }
    return DefWindowProcW(wnd_, m, wp, lp);
}
