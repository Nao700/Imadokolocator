// Sends the grid locator to the WSJT-X running on this PC. See docs/wsjtx-link.md.
#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

#include "jlog_link.h"

class WsjtxLink {
public:
    // Call this often. It sends when the grid is new, when a WSJT-X has been
    // started, and from time to time.
    void send(const std::string& grid);
    void stop();
    bool found() const { return !ports_.empty(); }
    bool failed() const { return failed_; }
    // The setting of WSJT-X that makes it ignore the grid, or null. WSJT-X never
    // answers, so this comes from its settings file.
    const wchar_t* blocked_by() const { return blocked_by_; }

private:
    JlogLink socket_;  // to any port of this PC
    std::vector<uint16_t> ports_;
    std::string sent_;
    ULONGLONG search_tick_ = 0, sent_tick_ = 0;
    bool failed_ = false;
    const wchar_t* blocked_by_ = nullptr;
};
