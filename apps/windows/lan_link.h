// Sends the current place to a JLOG on another PC of the same LAN.
// See docs/lan-link.md.
#pragma once

#include <windows.h>

#include <cstdint>
#include <string>

#include "imdk/lan_link.h"

// From the random source of Windows, for keys and names.
void random_bytes(uint8_t* p, size_t n);
bool is_ipv4(const std::wstring& address);

class LanLink {
public:
    ~LanLink() { close(); }

    // `message` is posted to the window when something arrives: call on_socket() then.
    // Without an address, JLOG is searched in all networks of this PC.
    // False when the code is wrong or Windows gives no socket.
    bool start(HWND window, UINT message, const std::string& code, const std::string& device,
               const std::wstring& address, int port);
    // Sends the last message, if JLOG is there.
    void stop(const std::string& last);

    void send(const std::string& message, const std::string& same);
    void on_socket();

    bool running() const { return sender_.state() != imdk::LanSender::State::Stopped; }
    bool failed() const { return failed_; }  // no network
    const imdk::LanSender& sender() const { return sender_; }

private:
    void close();
    void pump();
    bool send_to(const std::string& data, uint32_t address, uint16_t port) const;  // both in network order

    imdk::LanSender sender_;
    uintptr_t socket_ = ~uintptr_t{0};  // INVALID_SOCKET
    bool started_ = false, failed_ = false;
    uint32_t given_ = 0, peer_ = 0;
    uint16_t port_ = 0, peer_port_ = 0;
};
