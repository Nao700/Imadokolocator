#include "receiver.h"

#include <Preferences.h>

#include <cstdio>

using imdk::NmeaParser;

namespace {
constexpr uint32_t kTryMs = 2200;     // receivers send at least once a second
constexpr uint32_t kQuietMs = 1200;   // nothing at all on the line for this long: no receiver there
constexpr uint32_t kSilentMs = 5000;
constexpr uint32_t kLostMs = 15000;   // look at the other ports again
constexpr int kBauds[] = {115200, 9600, 38400};
constexpr size_t kMaxReports = 40;
}  // namespace

void Receiver::begin(bool cap) {
    cap_ = cap;
    xTaskCreatePinnedToCore(task, "receiver", 12288, this, 3, nullptr, 0);
}

void Receiver::task(void* self) { static_cast<Receiver*>(self)->run(); }

void Receiver::replay(const std::string& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    wanted_ = path;
    changed_ = true;
    info_ = LinkInfo();
    reports_.clear();
}

LinkInfo Receiver::info() {
    std::lock_guard<std::mutex> lock(mutex_);
    return info_;
}

std::vector<Receiver::Report> Receiver::take_reports() {
    std::vector<Report> r;
    std::lock_guard<std::mutex> lock(mutex_);
    r.swap(reports_);
    return r;
}

bool Receiver::interrupted() {
    std::lock_guard<std::mutex> lock(mutex_);
    return changed_;
}

void Receiver::set_state(LinkInfo::State s, const std::string& port, int baud) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (changed_) return;  // it is already about another source
    info_.state = s;
    info_.port = port;
    info_.baud = baud;
}

NmeaParser::Event Receiver::feed(char c) {
    casic_.feed(c, millis());
    const NmeaParser::Event e = parser_.feed(c);
    if (e == NmeaParser::Event::Fix) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!changed_) {
            info_.fix = parser_.fix();
            if (info_.fix.valid) {
                info_.had_fix = true;
                info_.fix_ms = millis();
            }
        }
    }
    if (e == NmeaParser::Event::L1s) on_l1s(parser_.l1s());
    if (ubx_.feed(static_cast<uint8_t>(c))) {
        imdk::L1sFrame frame;
        if (ubx_.type() != imdk::kUbxRxmSfrbx)
            reply_ += setup_.handle(ubx_);
        else if (imdk::l1s_from_sfrbx(ubx_.payload(), ubx_.size(), frame))
            on_l1s(frame);
    }
    return e;
}

void Receiver::on_l1s(const imdk::L1sFrame& frame) {
    if (!frame.crc_ok()) return;
    const imdk::Fix& f = parser_.fix();
    Report r;
    // Messages leave out the year, and this device has no clock of its own.
    const bool ok = f.has_date && decoder_.decode(frame, {f.year, f.month, f.day, f.hour, f.minute}, r.report);
    r.time = japan_time(f);
    std::lock_guard<std::mutex> lock(mutex_);
    if (changed_) return;
    info_.had_l1s = true;
    info_.l1s_ms = millis();
    if (ok && reports_.size() < kMaxReports) reports_.push_back(std::move(r));
}

void Receiver::run() {
    std::vector<Port> ports;
    if (cap_) ports.push_back({"Cap", 15, 13, false});
    // Units differ in which of the two signal wires they send on.
    ports.push_back({"Grove", 1, 2, true});
    ports.push_back({"Grove", 2, 1, true});

    constexpr size_t kSpeeds = sizeof kBauds / sizeof *kBauds;
    const size_t tries = ports.size() * kSpeeds;

    // Starts with the receiver of the last time.
    Preferences saved;
    saved.begin("receiver", false);
    size_t good = saved.getUInt("found", 0) % tries;
    for (size_t i = good;;) {
        std::string path;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            path = wanted_;
            changed_ = false;
        }
        if (!path.empty()) {
            play(path);
            i = good;
            continue;
        }
        const uint32_t start = millis();
        const bool found = listen(ports[i / kSpeeds], kBauds[i % kSpeeds], [&] {
            if (good != i) saved.putUInt("found", i);
            good = i;
        });
        // One that went quiet is looked for at the same place first.
        if (found || interrupted()) continue;
        // A dead line stays dead at every speed.
        i = millis() - start < kTryMs ? (i / kSpeeds + 1) * kSpeeds : i + 1;
        i %= tries;
    }
}

bool Receiver::listen(const Port& p, int baud, const std::function<void()>& found) {
    parser_.reset();
    ubx_.reset();
    setup_ = imdk::UbxL1sSetup();
    casic_ = imdk::CasicL1sSetup();
    reply_.clear();
    set_state(LinkInfo::State::Searching, p.name, baud);
    // Only listens at first: this could be the pin that the receiver sends on.
    HardwareSerial& port = Serial1;
    port.setRxBufferSize(4096);
    port.begin(static_cast<unsigned long>(baud), SERIAL_8N1, p.rx, -1);
    pinMode(p.tx, INPUT);

    bool locked = false, silent = false, heard = false;
    int asked = 0;
    uint32_t ask_at = 0;
    const uint32_t start = millis();
    uint32_t last = start;
    while (!interrupted()) {
        uint8_t buf[256];
        const size_t waiting = static_cast<size_t>(port.available());
        const size_t n = waiting ? port.read(buf, waiting < sizeof buf ? waiting : sizeof buf) : 0;
        if (!n) vTaskDelay(pdMS_TO_TICKS(10));
        heard |= n > 0;
        for (size_t i = 0; i < n; ++i) {
            if (feed(static_cast<char>(buf[i])) == NmeaParser::Event::None) continue;
            last = millis();
            if (!locked || silent) set_state(LinkInfo::State::Receiving, p.name, baud);
            if (!locked) {
                port.setPins(-1, p.tx);
                found();
            }
            locked = true;
            silent = false;
        }
        const uint32_t quiet = millis() - last;
        if (!locked) {
            if (quiet > kTryMs || (!heard && quiet > kQuietMs)) break;
            continue;
        }
        if (p.ublox && asked < 3 && !setup_.answered() && static_cast<int32_t>(millis() - ask_at) >= 0) {
            // The speed stays: a receiver left at another one would be hard to find for the next device.
            if (!asked++) setup_.begin(baud, false);
            ask_at = millis() + 2000;
            const std::string q = setup_.questions();
            port.write(reinterpret_cast<const uint8_t*>(q.data()), q.size());
        }
        // On Grove a u-blox receiver gets the time to answer first.
        if (!p.ublox || (asked == 3 && !setup_.answered() && static_cast<int32_t>(millis() - ask_at) >= 0))
            reply_ += casic_.poll(millis());
        if (!reply_.empty()) {
            port.write(reinterpret_cast<const uint8_t*>(reply_.data()), reply_.size());
            reply_.clear();
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!changed_) {
                info_.l1s_ready = setup_.enabled() || casic_.enabled(millis());
                info_.l1s_old_chip = casic_.too_old();
                info_.chip = casic_.version();
            }
        }
        if (quiet > kSilentMs && !silent) {
            silent = true;
            set_state(LinkInfo::State::Silent, p.name, baud);
        }
        if (quiet > kLostMs) break;
    }
    port.end();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        info_.l1s_ready = info_.l1s_old_chip = false;
        info_.chip.clear();
    }
    return locked;
}

void Receiver::play(const std::string& path) {
    parser_.reset();
    ubx_.reset();
    std::FILE* f = std::fopen(path.c_str(), "rb");
    set_state(LinkInfo::State::Replaying, path.substr(path.rfind('/') + 1), 0);
    // One second of real time per second of recorded time; again from the start at the end.
    int last_second = -1;
    char line[160];
    while (f && !interrupted()) {
        if (!std::fgets(line, sizeof line, f)) {
            if (last_second < 0) break;  // no positions in it
            std::rewind(f);
            last_second = -1;
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        NmeaParser peek;
        for (const char* c = line; *c; ++c) peek.feed(*c);
        if (peek.fix().has_time && peek.fix().second != last_second) {
            if (last_second >= 0)
                for (int i = 0; i < 20 && !interrupted(); ++i) vTaskDelay(pdMS_TO_TICKS(50));
            last_second = peek.fix().second;
        }
        for (const char* c = line; *c; ++c) feed(*c);
    }
    if (f) std::fclose(f);
    while (!interrupted()) vTaskDelay(pdMS_TO_TICKS(50));  // unreadable: until the user picks something else
}
