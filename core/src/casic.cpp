#include "imdk/casic.h"

#include <cstdio>
#include <cstring>

namespace imdk {

namespace {
constexpr uint32_t kStepMs = 1000, kAgainMs = 20000;
constexpr int kQuestions = 3;
const char kAskVersion[] = "$PCAS06,0*1B\r\n";
const char kAllSignals[] = "$PCAS04,FF*29\r\n";  // L1S among them
// CFG-MSG: $QZQSM once a second
const char kSendQzqsm[] = "\xBA\xCE\x04\x00\x06\x01\x4E\x19\x01\x00\x52\x19\x07\x01";

int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
}  // namespace

void CasicL1sSetup::feed(char c, uint32_t now_ms) {
    if (c == '$') {
        active_ = true;
        len_ = 0;
        return;
    }
    if (!active_) return;
    if (c != '\r' && c != '\n') {
        if (len_ + 1 < sizeof line_) line_[len_++] = c;
        else active_ = false;
        return;
    }
    active_ = false;
    if (len_ < 4 || line_[len_ - 3] != '*') return;
    int sum = 0;
    for (size_t i = 0; i < len_ - 3; ++i) sum ^= static_cast<uint8_t>(line_[i]);
    if (hex(line_[len_ - 2]) * 16 + hex(line_[len_ - 1]) != sum) return;
    line_[len_ - 3] = 0;
    if (std::strncmp(line_, "QZQSM,", 6) == 0) {
        heard_ = true;
        heard_ms_ = now_ms;
    } else if (std::strncmp(line_, "GPTXT,", 6) == 0) {  // "GPTXT,01,01,02,SW=URANUS6,V6.3.8.0"
        const char* sw = std::strstr(line_, "SW=");
        const char* v = sw ? std::strstr(sw, ",V") : nullptr;
        if (v) version_ = v + 1;
    }
}

bool CasicL1sSetup::too_old() const {
    int a = 0, b = 0, c = 0;
    if (std::sscanf(version_.c_str(), "V%d.%d.%d", &a, &b, &c) != 3) return false;
    return a != 6 ? a < 6 : b != 3 ? b < 3 : c < 8;
}

std::string CasicL1sSetup::poll(uint32_t now_ms) {
    if (started_ && static_cast<int32_t>(now_ms - next_ms_) < 0) return "";
    started_ = true;
    next_ms_ = now_ms + kStepMs;
    if (version_.empty()) return asked_ < kQuestions ? ++asked_, kAskVersion : "";
    if (too_old() || (step_ == 0 && enabled(now_ms))) return "";
    if (step_ == 0) {
        step_ = 1;
        return kAllSignals;
    }
    step_ = 0;
    next_ms_ = now_ms + kAgainMs;
    return std::string(kSendQzqsm, sizeof kSendQzqsm - 1);
}

}  // namespace imdk
