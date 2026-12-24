// The map in the window of the disaster reports. Works offline, from the
// outlines in data/l1s_map.bin that are part of the program.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "imdk/l1s.h"
#include "imdk/l1s_map.h"
#include "theme.h"

class AlertMap {
public:
    explicit AlertMap(const Theme& theme) : theme_(theme) {}
    ~AlertMap();
    HWND create(HWND parent, HINSTANCE inst, int id);
    void set_font(HFONT font, UINT dpi);
    // The report to show, null for none. Moves the view only when it is another one.
    void show(const imdk::L1sReport* r, imdk::AreaMatch match);
    void set_place(bool known, double lat, double lon);

private:
    struct Point {
        double x, y;  // degrees of longitude, and Mercator with the same scale at the equator
    };
    struct Ring {
        Point min, max;
        std::vector<Point> points;
    };
    struct Shape {
        bool closed = true;
        bool partial = false;  // only somewhere in the area
        bool sea = false;
        std::vector<Ring> rings;
    };
    struct Canvas {
        HDC dc;
        int width, height;
        double scale;  // pixels per degree
        double dpi;
        int px(double v) const { return static_cast<int>(v * dpi / 96 + 0.5); }
    };

    static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp);
    LRESULT handle(UINT m, WPARAM wp, LPARAM lp);
    static Point project(double lat, double lon);
    static Shape convert(const imdk::MapShape& s);
    void load();
    void fit();
    void fit_japan();
    void fit_box(Point min, Point max, double least);
    void zoom(double factor, POINT at);
    void press(int button);
    int button_at(POINT p) const;
    RECT button_rect(int i) const;
    POINT place(const Canvas& c, Point p) const;
    void draw_shape(const Canvas& c, const Shape& s, COLORREF fill, COLORREF line, int width) const;
    void draw_map(const Canvas& c) const;
    void draw_symbol(const Canvas& c, POINT at, int symbol) const;
    void draw_labels(HDC dc, const RECT& client) const;
    void paint();
    COLORREF alert_color() const;
    int px(int v) const { return MulDiv(v, static_cast<int>(dpi_), 96); }

    const Theme& theme_;
    HWND wnd_ = nullptr;
    HFONT font_ = nullptr;  // not owned
    HFONT small_ = nullptr;
    UINT dpi_ = 96;

    imdk::MemorySource source_{nullptr, 0};
    imdk::L1sMap map_;
    Shape land_;
    std::vector<Shape> prefectures_;

    std::string key_;
    bool shown_ = false;
    imdk::L1sReport report_;  // without its texts
    imdk::AreaMatch match_ = imdk::AreaMatch::Unknown;
    std::vector<Shape> areas_;
    bool place_known_ = false;
    double lat_ = 0, lon_ = 0;

    Point center_ = {137.5, 40};
    double span_ = 30;          // degrees across the shorter side
    bool moved_ = false;        // by hand
    bool dragging_ = false;
    POINT drag_ = {};
};
