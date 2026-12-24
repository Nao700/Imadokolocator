// u-blox binary messages, as far as L1S needs them: receiving L1S frames, and
// asking a receiver (generation 9 and later) to send them.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "imdk/l1s.h"

namespace imdk {

class UbxParser {
public:
    // True when a whole message with a correct checksum has arrived.
    // NMEA between the messages is skipped.
    bool feed(uint8_t c);
    // class << 8 | id
    unsigned type() const { return buf_[0] << 8 | buf_[1]; }
    const uint8_t* payload() const { return buf_ + 4; }
    size_t size() const { return need_ - 6; }
    void reset() { *this = UbxParser(); }

private:
    uint8_t buf_[600] = {};  // class, id, length, payload, checksum
    size_t len_ = 0, need_ = 0;
    int sync_ = 0;
};

constexpr unsigned kUbxRxmSfrbx = 0x0213;
constexpr unsigned kUbxCfgValset = 0x068A;
constexpr unsigned kUbxCfgValget = 0x068B;
constexpr unsigned kUbxAck = 0x0501;
constexpr unsigned kUbxNak = 0x0500;

std::string ubx_message(unsigned type, const std::string& payload);

// The L1S message in a UBX-RXM-SFRBX payload; false for every other signal.
bool l1s_from_sfrbx(const uint8_t* payload, size_t size, L1sFrame& out);

// Turns on L1S in a u-blox receiver. Only the receiver's RAM is changed, so
// unplugging it undoes everything, and restore() undoes it at once.
// Receivers that do not understand the questions are left alone.
class UbxL1sSetup {
public:
    // `baud`: the current speed. Slow links have no room for L1S next to the
    // usual sentences: if `may_change_baud`, the link is made faster, otherwise
    // sentences that are not used here are turned off.
    void begin(int baud, bool may_change_baud);

    // What to send first; it may be sent again while answered() is false.
    std::string questions() const;
    // What to send in reply to a message from the receiver; often nothing.
    std::string handle(const UbxParser& message);
    // The speed the receiver changes to after the last handle(), or 0.
    int take_new_baud();
    // Puts the changed settings back.
    std::string restore() const;

    bool answered() const { return answered_; }
    bool enabled() const { return enabled_; }  // the receiver has L1S turned on

private:
    struct Item {
        uint32_t key;
        uint64_t value;
    };
    std::vector<Item> wanted(int group) const;

    int baud_ = 0, new_baud_ = 0;
    bool may_change_baud_ = false, answered_ = false, enabled_ = false;
    bool done_[3] = {};
    std::vector<Item> before_[3];
};

}  // namespace imdk
