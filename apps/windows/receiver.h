// Reads a GNSS receiver on a serial port, or replays a recorded NMEA file,
// on a background thread.
#pragma once

#include <windows.h>

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "imdk/nmea.h"
#include "imdk/ubx.h"

enum class LinkState {
    Stopped,
    Opening,
    Detecting,   // trying baud rates
    Receiving,   // valid NMEA is arriving
    Silent,      // the port is open but no NMEA arrives
    Lost,        // cannot open the port, or it was unplugged; retrying
    Finished,    // end of the replayed file
};

struct ReceiverStatus {
    LinkState state = LinkState::Stopped;
    int baud = 0;
    int first_baud = 0;        // before the link was made faster for L1S
    DWORD error = 0;           // with Lost
    imdk::Fix fix;
    ULONGLONG fix_tick = 0;    // GetTickCount64 of the last valid position, 0: none
    bool l1s_ready = false;    // the receiver was asked for L1S and agreed
    ULONGLONG l1s_tick = 0;    // of the last L1S message of any kind, 0: none
};

class Receiver {
public:
    ~Receiver() { stop(); }

    // `message` is posted to `window` whenever the status changes.
    void set_target(HWND window, UINT message) {
        window_ = window;
        message_ = message;
    }
    // baud 0 detects the rate; `hint` is tried first.
    void start_serial(const std::wstring& port, int baud, int hint);
    void start_replay(const std::wstring& path);
    void stop();
    bool running() const { return thread_.joinable(); }
    ReceiverStatus status();
    // The disaster reports that arrived since the last call, repetitions included.
    std::vector<imdk::L1sReport> take_reports();

private:
    void run_serial(std::wstring port, int baud, int hint);
    void run_replay(std::wstring path);
    bool read_port(HANDLE h, int baud, int hint);
    void set_state(LinkState s, int baud = 0, DWORD error = 0);
    imdk::NmeaParser::Event feed(char c);
    void on_l1s(const imdk::L1sFrame& frame);
    void notify();
    bool wait(DWORD ms);  // false when stopping

    HWND window_ = nullptr;
    UINT message_ = 0;
    std::thread thread_;
    HANDLE stop_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::atomic<bool> posted_{false};
    std::mutex mutex_;
    ReceiverStatus status_;
    std::vector<imdk::L1sReport> reports_;
    // Worker thread only.
    imdk::NmeaParser parser_;
    imdk::UbxParser ubx_;
    imdk::L1sDecoder l1s_;
    imdk::UbxL1sSetup setup_;
    std::string reply_;  // to be sent to the receiver
};
