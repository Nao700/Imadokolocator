#include "imdk/ubx.h"

#include <cstring>

namespace imdk {

namespace {

constexpr uint32_t kQzss = 0x10310024, kQzssL1ca = 0x10310012, kQzssL1s = 0x10310014;
constexpr uint32_t kUart1Ubx = 0x10740001, kUart1Baud = 0x40520001, kSfrbxUart1 = 0x20910232;
constexpr uint32_t kUsbUbx = 0x10780001, kSfrbxUsb = 0x20910234;
constexpr uint32_t kGllUart1 = 0x209100CA, kGsaUart1 = 0x209100C0, kGsvUart1 = 0x209100C5, kVtgUart1 = 0x209100B1;
constexpr int kGroups = 3;  // signals, UART1, USB
constexpr int kSlow = 19200, kFast = 38400;

// Bits 28 to 30 of a key give the size of its value.
int value_size(uint32_t key) {
    switch (key >> 28 & 7) {
        case 1:
        case 2: return 1;
        case 3: return 2;
        case 4: return 4;
        case 5: return 8;
    }
    return 0;
}

void put(std::string& s, uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) s += static_cast<char>(v >> (8 * i) & 0xFF);
}

uint64_t get(const uint8_t* p, int bytes) {
    uint64_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= static_cast<uint64_t>(p[i]) << (8 * i);
    return v;
}

}  // namespace

bool UbxParser::feed(uint8_t c) {
    if (sync_ < 2) {
        if (sync_ == 1 && c == 0x62) {
            sync_ = 2;
            len_ = 0;
            need_ = 4;
        } else {
            sync_ = c == 0xB5;
        }
        return false;
    }
    buf_[len_++] = c;
    if (len_ == 4) {
        need_ = 6 + (buf_[2] | static_cast<size_t>(buf_[3]) << 8);
        if (need_ > sizeof buf_) sync_ = 0;  // nothing that is needed here is this long
    }
    if (len_ < 6 || len_ < need_) return false;
    sync_ = 0;
    uint8_t a = 0, b = 0;
    for (size_t i = 0; i < need_ - 2; ++i) b = static_cast<uint8_t>(b + (a = static_cast<uint8_t>(a + buf_[i])));
    return a == buf_[need_ - 2] && b == buf_[need_ - 1];
}

std::string ubx_message(unsigned type, const std::string& payload) {
    std::string s = "\xB5\x62";
    put(s, type >> 8, 1);
    put(s, type & 0xFF, 1);
    put(s, payload.size(), 2);
    s += payload;
    uint8_t a = 0, b = 0;
    for (size_t i = 2; i < s.size(); ++i)
        b = static_cast<uint8_t>(b + (a = static_cast<uint8_t>(a + static_cast<uint8_t>(s[i]))));
    put(s, a, 1);
    put(s, b, 1);
    return s;
}

bool l1s_from_sfrbx(const uint8_t* p, size_t size, L1sFrame& out) {
    // The 250 bits are in 8 words. Older receivers do not give the signal
    // (byte 2), so the preamble and the CRC tell L1S from the other QZSS signals.
    if (size < 8 + 8 * 4 || p[0] != 5 || p[4] < 8) return false;
    L1sFrame f;
    f.prn = p[1] >= 1 && p[1] <= 9 ? 182 + p[1] : 0;
    for (int word = 0; word < 8; ++word)
        for (int i = 0; i < 4; ++i) f.bits[word * 4 + i] = p[8 + word * 4 + 3 - i];
    f.bits[31] &= 0xC0;
    if ((f.bits[0] != 0x53 && f.bits[0] != 0x9A && f.bits[0] != 0xC6) || !f.crc_ok()) return false;
    out = f;
    return true;
}

void UbxL1sSetup::begin(int baud, bool may_change_baud) {
    *this = UbxL1sSetup();
    baud_ = baud;
    may_change_baud_ = may_change_baud;
}

std::vector<UbxL1sSetup::Item> UbxL1sSetup::wanted(int group) const {
    if (group == 0) return {{kQzss, 1}, {kQzssL1ca, 1}, {kQzssL1s, 1}};
    if (group == 2) return {{kUsbUbx, 1}, {kSfrbxUsb, 1}};
    std::vector<Item> v = {{kUart1Ubx, 1}, {kSfrbxUart1, 1}};
    if (baud_ <= kSlow) {
        if (may_change_baud_)
            v.push_back({kUart1Baud, kFast});
        else
            for (uint32_t key : {kGllUart1, kGsaUart1, kGsvUart1, kVtgUart1}) v.push_back({key, 0});
    }
    return v;
}

std::string UbxL1sSetup::questions() const {
    std::string s;
    for (int g = 0; g < kGroups; ++g) {
        if (done_[g]) continue;
        std::string payload(4, '\0');  // version 0, layer 0: RAM
        for (const Item& i : wanted(g)) put(payload, i.key, 4);
        s += ubx_message(kUbxCfgValget, payload);
    }
    return s;
}

std::string UbxL1sSetup::handle(const UbxParser& m) {
    const uint8_t* p = m.payload();
    const size_t size = m.size();
    if (m.type() != kUbxCfgValget || size < 8 || p[0] != 1) return {};
    std::vector<Item> now;
    for (size_t at = 4; at + 4 < size;) {
        const uint32_t key = static_cast<uint32_t>(get(p + at, 4));
        const int bytes = value_size(key);
        at += 4;
        if (!bytes || at + bytes > size) return {};
        now.push_back({key, get(p + at, bytes)});
        at += bytes;
    }
    for (int g = 0; g < kGroups; ++g) {
        if (done_[g]) continue;
        std::string payload("\0\1\0\0", 4);  // version 0, RAM only
        std::vector<Item> before;
        size_t known = 0;
        const std::vector<Item> want = wanted(g);
        for (const Item& w : want)
            for (const Item& n : now) {
                if (n.key != w.key) continue;
                ++known;
                if (n.value == w.value) continue;
                before.push_back(n);
                put(payload, w.key, 4);
                put(payload, w.value, value_size(w.key));
                if (w.key == kUart1Baud) new_baud_ = static_cast<int>(w.value);
            }
        if (known != want.size()) continue;  // the answer to another question
        done_[g] = answered_ = true;
        if (g == 0) enabled_ = true;
        before_[g] = before;
        return before.empty() ? std::string() : ubx_message(kUbxCfgValset, payload);
    }
    return {};
}

int UbxL1sSetup::take_new_baud() {
    const int b = new_baud_;
    new_baud_ = 0;
    return b;
}

std::string UbxL1sSetup::restore() const {
    std::string s;
    // The speed of the link comes last (group 1).
    for (int g : {0, 2, 1}) {
        if (before_[g].empty()) continue;
        std::string payload("\0\1\0\0", 4);
        for (const Item& i : before_[g]) {
            put(payload, i.key, 4);
            put(payload, i.value, value_size(i.key));
        }
        s += ubx_message(kUbxCfgValset, payload);
    }
    return s;
}

}  // namespace imdk
