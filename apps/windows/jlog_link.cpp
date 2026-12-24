#include "jlog_link.h"

#include <winsock2.h>

static_assert(sizeof(SOCKET) == sizeof(uintptr_t), "a socket is kept as an integer");

JlogLink::~JlogLink() {
    if (socket_ != INVALID_SOCKET) closesocket(socket_);
    if (started_) WSACleanup();
}

bool JlogLink::send(const std::string& message, int port) {
    if (!started_) {
        WSADATA data;
        started_ = WSAStartup(MAKEWORD(2, 2), &data) == 0;
        if (!started_) return false;
    }
    if (socket_ == INVALID_SOCKET) socket_ = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socket_ == INVALID_SOCKET) return false;
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_port = htons(static_cast<u_short>(port));
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const int n = static_cast<int>(message.size());
    return sendto(socket_, message.data(), n, 0, reinterpret_cast<const sockaddr*>(&to), sizeof to) == n;
}
