// Light and dark colours, following the Windows "app mode" setting.
#pragma once

#include <windows.h>
#include <commctrl.h>

struct Palette {
    COLORREF back, card, border, text, sub, dim, good, wait, bad;
    COLORREF control, control_hot, select;  // buttons, combo boxes and list rows (dark only)
};

class Theme {
public:
    ~Theme();
    // Reads the Windows setting. True when the colours changed.
    bool update();
    bool dark() const { return dark_; }
    const Palette& colors() const;
    HBRUSH back_brush() const { return back_; }
    HBRUSH control_brush() const { return control_; }

    void apply_window(HWND w) const;  // title bar
    void apply_combo(HWND w);         // call once per combo box, again after a change
    void apply_list(HWND w);          // the same for list views
    // NM_CUSTOMDRAW of a push button or check box.
    LRESULT draw_button(const NMCUSTOMDRAW& cd, bool checkbox, bool on_card = false) const;
    // NM_CUSTOMDRAW of a list view.
    LRESULT draw_list(NMLVCUSTOMDRAW& cd) const;

private:
    static LRESULT CALLBACK combo_proc(HWND w, UINT m, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR self);
    static LRESULT CALLBACK list_proc(HWND w, UINT m, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR self);
    static LRESULT CALLBACK header_proc(HWND w, UINT m, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR self);
    void paint_combo(HWND w) const;
    LRESULT draw_header(const NMCUSTOMDRAW& cd) const;

    bool dark_ = false;
    HBRUSH back_ = nullptr, control_ = nullptr;
};
