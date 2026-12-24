#include "lan_link.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <bcrypt.h>

#include <algorithm>
#include <cstdlib>
#include <vector>

static_assert(sizeof(SOCKET) == sizeof(uintptr_t), "a socket is kept as an integer");

namespace {

// The broadcast addresses of the networks this PC is in. 255.255.255.255 would
// reach only one of them.
std::vector<uint32_t> broadcast_addresses() {
    std::vector<uint32_t> out;
    std::vector<uint64_t> buffer;  // aligned for the structures
    const auto list = [&] { return reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); };
    ULONG size = 16384, result = ERROR_BUFFER_OVERFLOW;
    for (int i = 0; i < 3 && result == ERROR_BUFFER_OVERFLOW; ++i) {
        buffer.resize(size / sizeof(uint64_t) + 1);
        result = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                      nullptr, list(), &size);
    }
    if (result != NO_ERROR) return out;
    for (const IP_ADAPTER_ADDRESSES* a = list(); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (const IP_ADAPTER_UNICAST_ADDRESS* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (u->Address.lpSockaddr->sa_family != AF_INET || u->OnLinkPrefixLength < 1 || u->OnLinkPrefixLength > 30) continue;
            const uint32_t own = ntohl(reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr)->sin_addr.s_addr);
            const uint32_t to = htonl(own | 0xffffffffu >> u->OnLinkPrefixLength);
            if (std::find(out.begin(), out.end(), to) == out.end()) out.push_back(to);
        }
    }
    return out;
}

uint32_t parse_ipv4(const std::wstring& s) {
    in_addr a = {};
    return InetPtonW(AF_INET, s.c_str(), &a) == 1 ? a.s_addr : 0;
}

std::string computer_name() {
    wchar_t b[MAX_COMPUTERNAME_LENGTH + 1] = {};
    DWORD n = MAX_COMPUTERNAME_LENGTH + 1;
    if (!GetComputerNameW(b, &n)) return "Windows";
    char out[256] = {};
    WideCharToMultiByte(CP_UTF8, 0, b, -1, out, sizeof out - 1, nullptr, nullptr);
    return out;
}

}  // namespace

void random_bytes(uint8_t* p, size_t n) {
    // Going on with predictable numbers would be worse than ending here.
    if (BCryptGenRandom(nullptr, p, static_cast<ULONG>(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) std::abort();
}

bool is_ipv4(const std::wstring& address) { return parse_ipv4(address) != 0; }

bool LanLink::start(HWND window, UINT message, const std::string& code, const std::string& device,
                    const std::wstring& address, int port) {
    close();
    WSADATA data;
    started_ = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    if (!started_) return false;
    socket_ = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    const BOOL on = TRUE;
    if (socket_ == INVALID_SOCKET ||
        setsockopt(socket_, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof on) != 0 ||
        WSAAsyncSelect(socket_, window, message, FD_READ) != 0 || !sender_.start(code, device, computer_name(), random_bytes)) {
        close();
        return false;
    }
    given_ = parse_ipv4(address);
    port_ = htons(static_cast<u_short>(port));
    return true;
}

void LanLink::close() {
    sender_.stop();
    if (socket_ != INVALID_SOCKET) closesocket(socket_);
    socket_ = INVALID_SOCKET;
    if (started_) WSACleanup();
    started_ = failed_ = false;
}

void LanLink::stop(const std::string& last) {
    const std::string datagram = sender_.last_datagram(last);
    // Nobody waits for an answer any more, so a lost one is made up for by the copies.
    for (int i = 0; i < 3 && !datagram.empty(); ++i) send_to(datagram, peer_, peer_port_);
    close();
}

void LanLink::send(const std::string& message, const std::string& same) {
    sender_.set_message(message, same);
    pump();
}

void LanLink::on_socket() {
    char buffer[imdk::kLanMaxDatagram + 1];
    // An error belongs to one datagram, such as "nobody listens there", until none is left.
    for (int i = 0; i < 100 && socket_ != INVALID_SOCKET; ++i) {
        sockaddr_in from = {};
        int size = sizeof from;
        const int n = recvfrom(socket_, buffer, sizeof buffer, 0, reinterpret_cast<sockaddr*>(&from), &size);
        if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK) break;
        if (n > 0 && sender_.receive(std::string(buffer, static_cast<size_t>(n)))) {
            peer_ = from.sin_addr.s_addr;
            peer_port_ = from.sin_port;
        }
    }
    pump();
}

void LanLink::pump() {
    imdk::LanSender::Datagram d;
    while (socket_ != INVALID_SOCKET && sender_.poll(GetTickCount64(), d)) {
        bool sent = false;
        if (!d.search) {
            sent = send_to(d.data, peer_, peer_port_);
        } else if (given_) {
            sent = send_to(d.data, given_, port_);
        } else {
            for (uint32_t to : broadcast_addresses()) sent |= send_to(d.data, to, port_);
        }
        failed_ = !sent;
    }
}

bool LanLink::send_to(const std::string& data, uint32_t address, uint16_t port) const {
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_port = port;
    to.sin_addr.s_addr = address;
    const int n = static_cast<int>(data.size());
    return sendto(socket_, data.data(), n, 0, reinterpret_cast<const sockaddr*>(&to), sizeof to) == n;
}
