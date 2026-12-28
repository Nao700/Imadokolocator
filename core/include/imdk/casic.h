// Turns on L1S (災危通報) in a receiver with an AT6668, the chip of M5Stack's
// GPS units and GNSS Caps. It then sends $QZQSM, which NmeaParser reads.
// Needs firmware 6.3.8.0 of the chip; older ones accept the commands without effect.
// The commands are from https://github.com/qpsk1234/firmware/blob/l1s-develop/docs/L1S-SPEC.md
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace imdk {

class CasicL1sSetup {
public:
    // Everything that the receiver sends.
    void feed(char c, uint32_t now_ms);
    // What to send now; mostly nothing. Nothing is saved in the receiver, so
    // unplugging it undoes everything. Other receivers only get a question.
    std::string poll(uint32_t now_ms);

    const std::string& version() const { return version_; }  // "V6.3.8.0"; empty: unknown or another chip
    bool too_old() const;
    // $QZQSM is arriving. It comes every second, empty when there is no message.
    bool enabled(uint32_t now_ms) const { return heard_ && now_ms - heard_ms_ < 5000; }

private:
    char line_[96] = {};
    size_t len_ = 0;
    bool active_ = false;
    std::string version_;
    bool heard_ = false, started_ = false;
    uint32_t heard_ms_ = 0, next_ms_ = 0;
    int asked_ = 0, step_ = 0;
};

}  // namespace imdk
