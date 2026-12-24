#include "wsjtx_link.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <tlhelp32.h>

#include <algorithm>

#include "imdk/wsjtx.h"

namespace {

constexpr ULONGLONG kSearchMs = 2000;
// For a WSJT-X that was still starting, or whose settings were changed since.
constexpr ULONGLONG kRepeatMs = 30000;

std::vector<DWORD> wsjtx_processes() {
    std::vector<DWORD> out;
    const HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (list == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W p = {};
    p.dwSize = sizeof p;
    for (BOOL ok = Process32FirstW(list, &p); ok; ok = Process32NextW(list, &p))
        if (lstrcmpiW(p.szExeFile, L"wsjtx.exe") == 0) out.push_back(p.th32ProcessID);
    CloseHandle(list);
    return out;
}

// WSJT-X takes requests at the port it sends from, which Windows picks anew at
// every start. Looking it up leaves the port of the "UDP Server" to the logger.
std::vector<uint16_t> wsjtx_ports() {
    std::vector<uint16_t> out;
    const std::vector<DWORD> processes = wsjtx_processes();
    if (processes.empty()) return out;
    std::vector<DWORD> buffer;  // aligned for the structure
    DWORD size = 16384, result = ERROR_INSUFFICIENT_BUFFER;
    for (int i = 0; i < 3 && result == ERROR_INSUFFICIENT_BUFFER; ++i) {
        buffer.resize(size / sizeof(DWORD) + 1);
        size = static_cast<DWORD>(buffer.size() * sizeof(DWORD));
        result = GetExtendedUdpTable(buffer.data(), &size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0);
    }
    if (result != NO_ERROR) return out;
    const auto* table = reinterpret_cast<const MIB_UDPTABLE_OWNER_PID*>(buffer.data());
    for (DWORD i = 0; i < table->dwNumEntries; ++i) {
        const MIB_UDPROW_OWNER_PID& row = table->table[i];
        if (row.dwLocalAddr != htonl(INADDR_ANY) && row.dwLocalAddr != htonl(INADDR_LOOPBACK)) continue;
        if (std::find(processes.begin(), processes.end(), row.dwOwningPid) == processes.end()) continue;
        out.push_back(ntohs(static_cast<u_short>(row.dwLocalPort)));
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::wstring variable(const wchar_t* name) {
    wchar_t b[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(name, b, MAX_PATH);
    return n && n < MAX_PATH ? b : L"";
}

const wchar_t* setting_in_the_way() {
    // The lock tells that the instance with these settings is running, and not
    // only one with a --rig-name, which has its own.
    if (GetFileAttributesW((variable(L"TEMP") + L"\\WSJT-X.lock").c_str()) == INVALID_FILE_ATTRIBUTES) return nullptr;
    const std::wstring file = variable(L"LOCALAPPDATA") + L"\\WSJT-X\\WSJT-X.ini";
    const auto off = [&](const wchar_t* key) {
        wchar_t b[8] = {};
        GetPrivateProfileStringW(L"Configuration", key, L"", b, 8, file.c_str());
        return lstrcmpiW(b, L"false") == 0;  // says nothing when the key is missing
    };
    if (off(L"AutoGrid")) return L"AutoGrid";
    if (off(L"AcceptUDPRequests")) return L"Accept UDP requests";
    return nullptr;
}

}  // namespace

void WsjtxLink::send(const std::string& grid) {
    const ULONGLONG now = GetTickCount64();
    bool due = grid != sent_ || now - sent_tick_ >= kRepeatMs;
    if (due || now - search_tick_ >= kSearchMs) {
        std::vector<uint16_t> ports = wsjtx_ports();
        search_tick_ = now;
        const wchar_t* const blocked_by = ports.empty() ? nullptr : setting_in_the_way();
        due |= blocked_by_ && !blocked_by;  // just turned on
        blocked_by_ = blocked_by;
        due |= ports != ports_;
        ports_ = std::move(ports);
    }
    if (!due || ports_.empty()) return;
    const std::string message = imdk::wsjtx_location(grid);
    failed_ = false;
    for (uint16_t port : ports_) failed_ |= !socket_.send(message, port);
    sent_ = grid;
    sent_tick_ = now;
}

void WsjtxLink::stop() {
    ports_.clear();
    sent_.clear();
    blocked_by_ = nullptr;
    failed_ = false;
}
