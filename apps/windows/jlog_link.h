// Sends the current place to the logging software JLOG on the same PC, over
// UDP. See docs/jlog-link.md.
#pragma once

#include <cstdint>
#include <string>

class JlogLink {
public:
    static constexpr int kDefaultPort = 17390;

    ~JlogLink();
    // False when Windows refuses to send. Nobody listening is not an error.
    bool send(const std::string& message, int port);

private:
    uintptr_t socket_ = ~uintptr_t{0};  // INVALID_SOCKET
    bool started_ = false;
};
