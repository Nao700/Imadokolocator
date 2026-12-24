// Carries the messages of operating_place.h between devices: who may send is
// decided by a code that both sides know. See docs/lan-link.md.
//
// Only the datagrams are made and read here. Sockets, or BLE, are up to the app.
// Times are milliseconds of any clock that only goes forward.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace imdk {

constexpr int kLanPort = 17391;
constexpr size_t kLanMaxDatagram = 4096;

// Fills the buffer from the secure random source of the platform.
using RandomBytes = std::function<void(uint8_t*, size_t)>;

// The code of a receiver, such as "7K2M-Q9XA-0RTB-5HW3": 75 random bits and a check character.
std::string make_lan_code(const RandomBytes& random);
// The 16 characters of a code as typed: any case, with or without separators,
// O for 0 and I or L for 1. Empty when it is not a code.
std::string normalize_lan_code(const std::string& typed);
// A random name for a device, to be kept in its settings.
std::string make_lan_device(const RandomBytes& random);

class LanSender {
public:
    enum class State { Stopped, Searching, Connected };

    // False for a wrong code. The name is shown by the receiver.
    bool start(const std::string& code, const std::string& device, const std::string& name, RandomBytes random);
    void stop() { state_ = State::Stopped; }

    // The message to deliver. It is sent at once when `same` changes, and repeated otherwise.
    void set_message(const std::string& message, const std::string& same);

    struct Datagram {
        std::string data;
        bool search = false;  // to everyone; otherwise to the receiver that was found
    };
    // The next datagram that is due. To be called after every receive() and at least once a second.
    bool poll(uint64_t now, Datagram& out);
    // True when this datagram came from the receiver: its address is the one to send to.
    bool receive(const std::string& datagram);
    // A last message, for the moment before stop(). Empty when there is no receiver.
    // It is not repeated by poll(), so send it a few times.
    std::string last_datagram(const std::string& message);

    State state() const { return state_; }
    // The receiver has confirmed a message, and none is missing since.
    bool delivered() const { return state_ == State::Connected && acked_ > 0 && unanswered_ < 2; }
    const std::string& receiver_name() const { return receiver_name_; }

private:
    void search();
    std::string place(const std::string& message);

    State state_ = State::Stopped;
    std::string key_, device_, name_, nonce_, session_, receiver_name_;
    std::string message_, same_, sent_same_;
    RandomBytes random_;
    bool sent_ = false;
    uint64_t sent_at_ = 0;
    uint32_t seq_ = 0, acked_ = 0;
    int unanswered_ = 0;
};

// The other side, for JLOG and for the tests.
class LanReceiver {
public:
    bool start(const std::string& code, const std::string& name, RandomBytes random);

    struct Message {
        std::string device;  // stays the same for a device
        std::string name;
        std::string text;    // what LanSender::set_message got
    };
    // Returns the answer, to be sent to where the datagram came from. Empty: no answer.
    // `got` is true when the datagram brought a message.
    std::string receive(const std::string& datagram, uint64_t now, Message& message, bool& got);

private:
    struct Session {
        std::string device, name, nonce, id;
        uint32_t seq = 0;
        uint64_t seen = 0;
    };
    std::string key_, name_;
    RandomBytes random_;
    std::vector<Session> sessions_;
};

}  // namespace imdk
