#include "imdk/lan_link.h"

#include <algorithm>
#include <utility>

#include "imdk/sha256.h"

namespace imdk {

namespace {

constexpr uint64_t kSearchMs = 3000;
constexpr uint64_t kRepeatMs = 5000;  // the receiver gives up after 15 s
constexpr uint64_t kRetryMs = 2000;   // without an answer
constexpr int kMaxUnanswered = 4;     // then the receiver is searched again
constexpr size_t kMaxSessions = 16;
constexpr size_t kMaxName = 64;
constexpr size_t kNonceBytes = 16, kDeviceBytes = 8, kMacBytes = 16;

const char kMagic[] = "IMADOKO-LAN1 ";
const char kLetters[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";  // without I, L, O and U

std::string hex(const uint8_t* p, size_t n) {
    std::string s;
    for (size_t i = 0; i < n; ++i) {
        s += "0123456789abcdef"[p[i] >> 4];
        s += "0123456789abcdef"[p[i] & 15];
    }
    return s;
}

std::string random_hex(const RandomBytes& random, size_t n) {
    std::vector<uint8_t> b(n);
    random(b.data(), n);
    return hex(b.data(), n);
}

bool is_hex(const std::string& s, size_t bytes) {
    return s.size() == bytes * 2 && s.find_first_not_of("0123456789abcdef") == std::string::npos;
}

// Finds one wrong character, and two neighbours that were swapped.
char check_letter(const std::string& code) {
    int sum = 0;
    for (int i = 0; i < 15; ++i) sum += (i + 1) * static_cast<int>(std::string(kLetters).find(code[i]));
    return kLetters[sum % 31];
}

std::string make_key(const std::string& code) {
    const Digest d = hmac_sha256("imadoko-lan-1", code);
    return std::string(d.begin(), d.end());
}

std::string seal(const std::string& key, const std::string& body) {
    return kMagic + hex(hmac_sha256(key, body).data(), kMacBytes) + "\n" + body;
}

struct Body {
    std::vector<std::string> words;  // of the first line
    std::string rest;
};

// False unless the datagram was made with this key.
bool open(const std::string& key, const std::string& datagram, Body& out) {
    const size_t magic = sizeof kMagic - 1, start = magic + kMacBytes * 2 + 1;
    if (key.empty() || datagram.size() > kLanMaxDatagram || datagram.size() < start) return false;
    if (datagram.compare(0, magic, kMagic) != 0 || datagram[start - 1] != '\n') return false;
    const std::string body = datagram.substr(start), mac = hex(hmac_sha256(key, body).data(), kMacBytes);
    unsigned difference = 0;  // takes the same time wherever they differ
    for (size_t i = 0; i < mac.size(); ++i) difference |= static_cast<unsigned>(mac[i] ^ datagram[magic + i]);
    if (difference) return false;
    const size_t end = body.find('\n');
    if (end == std::string::npos) return false;
    out.rest = body.substr(end + 1);
    out.words.assign(1, {});
    for (char c : body.substr(0, end)) {
        if (c == ' ')
            out.words.emplace_back();
        else
            out.words.back() += c;
    }
    return true;
}

uint32_t number(const std::string& s) {
    if (s.empty() || s.size() > 9) return 0;
    uint32_t v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return 0;
        v = v * 10 + static_cast<uint32_t>(c - '0');
    }
    return v;
}

// One short line; cut between characters of UTF-8.
std::string clean_name(const std::string& name) {
    std::string s;
    for (char c : name)
        if (static_cast<unsigned char>(c) >= 32 && c != 127) s += c;
    if (s.size() > kMaxName) {
        size_t n = kMaxName;
        while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
        s.resize(n);
    }
    return s;
}

}  // namespace

std::string make_lan_code(const RandomBytes& random) {
    uint8_t b[15];
    random(b, sizeof b);
    std::string s;
    for (uint8_t v : b) s += kLetters[v & 31];
    s += check_letter(s);
    return s.substr(0, 4) + "-" + s.substr(4, 4) + "-" + s.substr(8, 4) + "-" + s.substr(12);
}

std::string normalize_lan_code(const std::string& typed) {
    std::string s;
    for (char c : typed) {
        if (c == '-' || c == ' ') continue;
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (c == 'O') c = '0';
        if (c == 'I' || c == 'L') c = '1';
        if (std::string(kLetters).find(c) == std::string::npos) return {};
        s += c;
    }
    return s.size() == 16 && s[15] == check_letter(s) ? s : std::string();
}

std::string make_lan_device(const RandomBytes& random) { return random_hex(random, kDeviceBytes); }

bool LanSender::start(const std::string& code, const std::string& device, const std::string& name, RandomBytes random) {
    state_ = State::Stopped;
    const std::string c = normalize_lan_code(code);
    if (c.empty() || !is_hex(device, kDeviceBytes)) return false;
    key_ = make_key(c);
    device_ = device;
    name_ = clean_name(name);
    random_ = std::move(random);
    search();
    return true;
}

void LanSender::search() {
    state_ = State::Searching;
    nonce_ = random_hex(random_, kNonceBytes);  // makes every answer from before worthless
    session_.clear();
    receiver_name_.clear();
    sent_ = false;
    seq_ = acked_ = 0;
    unanswered_ = 0;
}

void LanSender::set_message(const std::string& message, const std::string& same) {
    message_ = message;
    same_ = same;
}

std::string LanSender::place(const std::string& message) {
    return seal(key_, "PLACE " + nonce_ + " " + session_ + " " + std::to_string(++seq_) + "\n" + message);
}

bool LanSender::poll(uint64_t now, Datagram& out) {
    if (state_ == State::Connected && unanswered_ >= kMaxUnanswered && now - sent_at_ >= kRetryMs) search();
    if (state_ == State::Searching) {
        if (sent_ && now - sent_at_ < kSearchMs) return false;
        out = {seal(key_, "HELLO " + device_ + " " + nonce_ + "\n" + name_), true};
    } else if (state_ == State::Connected) {
        if (message_.empty()) return false;
        if (sent_ && same_ == sent_same_ && now - sent_at_ < (unanswered_ ? kRetryMs : kRepeatMs)) return false;
        out = {place(message_), false};
        sent_same_ = same_;
        ++unanswered_;
    } else {
        return false;
    }
    sent_ = true;
    sent_at_ = now;
    return true;
}

bool LanSender::receive(const std::string& datagram) {
    Body b;
    if (state_ == State::Stopped || !open(key_, datagram, b)) return false;
    const auto& w = b.words;
    if (state_ == State::Searching && w.size() == 3 && w[0] == "WELCOME" && w[1] == nonce_ && is_hex(w[2], kNonceBytes)) {
        state_ = State::Connected;
        session_ = w[2];
        receiver_name_ = clean_name(b.rest);
        sent_ = false;
        return true;
    }
    if (state_ == State::Connected && w.size() == 4 && w[0] == "ACK" && w[1] == nonce_ && w[2] == session_) {
        const uint32_t seq = number(w[3]);
        if (seq <= acked_ || seq > seq_) return false;
        acked_ = seq;
        unanswered_ = static_cast<int>(seq_ - seq);
        return true;
    }
    return false;
}

std::string LanSender::last_datagram(const std::string& message) {
    return state_ == State::Connected ? place(message) : std::string();
}

bool LanReceiver::start(const std::string& code, const std::string& name, RandomBytes random) {
    sessions_.clear();
    key_.clear();
    const std::string c = normalize_lan_code(code);
    if (c.empty()) return false;
    key_ = make_key(c);
    name_ = clean_name(name);
    random_ = std::move(random);
    return true;
}

std::string LanReceiver::receive(const std::string& datagram, uint64_t now, Message& message, bool& got) {
    got = false;
    Body b;
    if (!open(key_, datagram, b)) return {};
    const auto& w = b.words;
    if (w.size() == 3 && w[0] == "HELLO" && is_hex(w[1], kDeviceBytes) && is_hex(w[2], kNonceBytes)) {
        auto s = std::find_if(sessions_.begin(), sessions_.end(),
                              [&](const Session& x) { return x.device == w[1] && x.nonce == w[2]; });
        if (s == sessions_.end()) {
            // Someone can repeat an old HELLO. That gets a new session, which only the
            // real device can use, and must not push out one that is in use.
            if (sessions_.size() >= kMaxSessions)
                sessions_.erase(std::min_element(sessions_.begin(), sessions_.end(), [](const Session& x, const Session& y) {
                    return std::make_pair(x.seq > 0, x.seen) < std::make_pair(y.seq > 0, y.seen);
                }));
            sessions_.push_back({w[1], clean_name(b.rest), w[2], random_hex(random_, kNonceBytes), 0, now});
            s = sessions_.end() - 1;
        }
        return seal(key_, "WELCOME " + s->nonce + " " + s->id + "\n" + name_);
    }
    if (w.size() == 4 && w[0] == "PLACE") {
        const uint32_t seq = number(w[3]);
        const auto s = std::find_if(sessions_.begin(), sessions_.end(),
                                    [&](const Session& x) { return x.nonce == w[1] && x.id == w[2]; });
        if (s == sessions_.end() || seq <= s->seq) return {};  // unknown, or a repetition
        s->seq = seq;
        s->seen = now;
        const Session current = *s;
        sessions_.erase(std::remove_if(sessions_.begin(), sessions_.end(),
                                       [&](const Session& x) { return x.device == current.device && x.id != current.id; }),
                        sessions_.end());
        message = {current.device, current.name, b.rest};
        got = true;
        return seal(key_, "ACK " + current.nonce + " " + current.id + " " + w[3] + "\n");
    }
    return {};
}

}  // namespace imdk
