#include "jlog_dialog.h"

#include <windowsx.h>

#include "imdk/lan_link.h"
#include "lan_link.h"
#include "resource.h"

namespace {

struct Context {
    const Theme& theme;
    JlogTarget& target;
};

std::wstring text_of(HWND dialog, int id) {
    wchar_t b[64] = {};
    GetDlgItemTextW(dialog, id, b, 64);
    std::wstring s = b;
    const size_t first = s.find_first_not_of(L" 　\t"), last = s.find_last_not_of(L" 　\t");
    return first == std::wstring::npos ? std::wstring() : s.substr(first, last - first + 1);
}

bool is_code(const std::wstring& s) {
    std::string narrow;
    for (wchar_t c : s) narrow += c < 128 ? static_cast<char>(c) : '?';
    return !imdk::normalize_lan_code(narrow).empty();
}

void enable_fields(HWND dialog) {
    const BOOL on = IsDlgButtonChecked(dialog, IDC_LAN_ON) == BST_CHECKED;
    EnableWindow(GetDlgItem(dialog, IDC_LAN_CODE), on);
    EnableWindow(GetDlgItem(dialog, IDC_LAN_ADDRESS), on);
}

bool accept(HWND dialog, JlogTarget& target) {
    const JlogTarget t = {IsDlgButtonChecked(dialog, IDC_LAN_ON) == BST_CHECKED, text_of(dialog, IDC_LAN_CODE),
                          text_of(dialog, IDC_LAN_ADDRESS)};
    int wrong = 0;
    if (t.lan && !is_code(t.code)) {
        wrong = IDC_LAN_CODE;
        SetDlgItemTextW(dialog, IDC_LAN_ERROR, L"登録コードが正しくありません。JLOG に出ている 16 文字を入れてください。");
    } else if (t.lan && !t.address.empty() && !is_ipv4(t.address)) {
        wrong = IDC_LAN_ADDRESS;
        SetDlgItemTextW(dialog, IDC_LAN_ERROR, L"アドレスは 192.168.1.10 のように入れるか、空欄にしてください。");
    }
    if (wrong) {
        SetFocus(GetDlgItem(dialog, wrong));
        return false;
    }
    target = t;
    return true;
}

INT_PTR CALLBACK proc(HWND dialog, UINT m, WPARAM wp, LPARAM lp) {
    Context* c = reinterpret_cast<Context*>(GetWindowLongPtrW(dialog, DWLP_USER));
    switch (m) {
        case WM_INITDIALOG:
            SetWindowLongPtrW(dialog, DWLP_USER, lp);
            c = reinterpret_cast<Context*>(lp);
            c->theme.apply_window(dialog);
            SetWindowTextW(dialog, L"JLOG への送り先");
            SetDlgItemTextW(dialog, IDC_LAN_ON, L"同じ LAN の、別の PC の JLOG へ送る");
            SetDlgItemTextW(dialog, IDC_LAN_CODE_LABEL, L"登録コード（送り先の JLOG の設定に出ている 16 文字）");
            SetDlgItemTextW(dialog, IDC_LAN_ADDRESS_LABEL, L"送り先の PC の IP アドレス（空欄なら自動で探します）");
            SetDlgItemTextW(dialog, IDOK, L"OK");
            SetDlgItemTextW(dialog, IDCANCEL, L"キャンセル");
            SendDlgItemMessageW(dialog, IDC_LAN_CODE, EM_LIMITTEXT, 40, 0);
            SendDlgItemMessageW(dialog, IDC_LAN_ADDRESS, EM_LIMITTEXT, 40, 0);
            CheckDlgButton(dialog, IDC_LAN_ON, c->target.lan ? BST_CHECKED : BST_UNCHECKED);
            SetDlgItemTextW(dialog, IDC_LAN_CODE, c->target.code.c_str());
            SetDlgItemTextW(dialog, IDC_LAN_ADDRESS, c->target.address.c_str());
            enable_fields(dialog);
            return TRUE;
        case WM_CTLCOLORDLG:
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            if (!c) return FALSE;
            const bool error = GetDlgCtrlID(reinterpret_cast<HWND>(lp)) == IDC_LAN_ERROR;
            SetBkColor(reinterpret_cast<HDC>(wp), c->theme.colors().back);
            SetTextColor(reinterpret_cast<HDC>(wp), error ? c->theme.colors().bad : c->theme.colors().text);
            return reinterpret_cast<INT_PTR>(c->theme.back_brush());
        }
        case WM_CTLCOLOREDIT:
            if (!c || !c->theme.dark()) return FALSE;
            SetBkColor(reinterpret_cast<HDC>(wp), c->theme.colors().control);
            SetTextColor(reinterpret_cast<HDC>(wp), c->theme.colors().text);
            return reinterpret_cast<INT_PTR>(c->theme.control_brush());
        case WM_NOTIFY: {
            const NMHDR* h = reinterpret_cast<NMHDR*>(lp);
            if (!c || h->code != NM_CUSTOMDRAW) return FALSE;
            SetWindowLongPtrW(dialog, DWLP_MSGRESULT,
                              c->theme.draw_button(*reinterpret_cast<NMCUSTOMDRAW*>(lp), h->idFrom == IDC_LAN_ON));
            return TRUE;
        }
        case WM_COMMAND:
            if (LOWORD(wp) == IDC_LAN_ON) enable_fields(dialog);
            if (LOWORD(wp) == IDCANCEL || (LOWORD(wp) == IDOK && accept(dialog, c->target))) EndDialog(dialog, LOWORD(wp));
            return TRUE;
    }
    return FALSE;
}

}  // namespace

bool ask_jlog_target(HWND owner, HINSTANCE inst, const Theme& theme, JlogTarget& target) {
    Context c = {theme, target};
    return DialogBoxParamW(inst, MAKEINTRESOURCEW(IDD_JLOG), owner, proc, reinterpret_cast<LPARAM>(&c)) == IDOK;
}
