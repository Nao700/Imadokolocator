#include "ports.h"

#include <windows.h>
#include <setupapi.h>

#include <algorithm>
#include <cwchar>

namespace {

// Ports device class, {4D36E978-E325-11CE-BFC1-08002BE10318}.
const GUID kPortsClass = {0x4d36e978, 0xe325, 0x11ce, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18}};

int port_number(const std::wstring& s) { return static_cast<int>(std::wcstol(s.c_str() + 3, nullptr, 10)); }

bool is_com(const std::wstring& s) { return s.size() > 3 && _wcsnicmp(s.c_str(), L"COM", 3) == 0; }

}  // namespace

std::vector<PortInfo> list_ports() {
    std::vector<PortInfo> out;

    HDEVINFO set = SetupDiGetClassDevsW(&kPortsClass, nullptr, nullptr, DIGCF_PRESENT);
    if (set != INVALID_HANDLE_VALUE) {
        SP_DEVINFO_DATA dev = {};
        dev.cbSize = sizeof dev;
        for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &dev); ++i) {
            HKEY key = SetupDiOpenDevRegKey(set, &dev, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
            if (key == INVALID_HANDLE_VALUE) continue;
            wchar_t name[64] = {};
            DWORD size = sizeof name - sizeof(wchar_t), type = 0;
            const bool ok = RegQueryValueExW(key, L"PortName", nullptr, &type, reinterpret_cast<BYTE*>(name), &size) ==
                                ERROR_SUCCESS && type == REG_SZ;
            RegCloseKey(key);
            if (!ok || !is_com(name)) continue;  // LPT ports share this class
            wchar_t friendly[256] = {};
            SetupDiGetDeviceRegistryPropertyW(set, &dev, SPDRP_FRIENDLYNAME, nullptr,
                                              reinterpret_cast<BYTE*>(friendly), sizeof friendly - sizeof(wchar_t),
                                              nullptr);
            std::wstring text = friendly;
            const size_t tail = text.rfind(std::wstring(L" (") + name);
            if (tail != std::wstring::npos) text.resize(tail);
            out.push_back({name, text.empty() ? name : std::wstring(name) + L"  " + text});
        }
        SetupDiDestroyDeviceInfoList(set);
    }

    // Some virtual port drivers register only here.
    HKEY key;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &key) == ERROR_SUCCESS) {
        for (DWORD i = 0;; ++i) {
            wchar_t value[256], data[64] = {};
            DWORD value_len = 256, size = sizeof data - sizeof(wchar_t), type = 0;
            const LONG r = RegEnumValueW(key, i, value, &value_len, nullptr, &type, reinterpret_cast<BYTE*>(data), &size);
            if (r == ERROR_NO_MORE_ITEMS) break;
            if (r != ERROR_SUCCESS || type != REG_SZ || !is_com(data)) continue;
            const std::wstring name = data;
            if (std::none_of(out.begin(), out.end(), [&](const PortInfo& p) { return p.name == name; }))
                out.push_back({name, name});
        }
        RegCloseKey(key);
    }
    std::sort(out.begin(), out.end(),
              [](const PortInfo& a, const PortInfo& b) { return port_number(a.name) < port_number(b.name); });
    return out;
}
