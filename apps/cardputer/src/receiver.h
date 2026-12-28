// Reads the GNSS receiver on a serial port, or replays a recording from the SD
// card, on a task of its own.
#pragma once

#include <Arduino.h>

#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "imdk/casic.h"
#include "imdk/nmea.h"
#include "imdk/ubx.h"
#include "model.h"

class Receiver {
public:
    // `cap`: this device has the connector for Caps (Cardputer ADV).
    void begin(bool cap);
    // Plays this file instead of listening to the receiver; empty: back to the receiver.
    void replay(const std::string& path);
    LinkInfo info();
    struct Report {
        imdk::L1sReport report;
        std::string time;
    };
    // The disaster reports that arrived since the last call, repetitions included.
    std::vector<Report> take_reports();

private:
    struct Port {
        const char* name;
        int8_t rx, tx;
        bool ublox;  // may be a u-blox receiver
    };

    static void task(void* self);
    [[noreturn]] void run();
    // True when there was a receiver. Calls found() as soon as that is certain.
    bool listen(const Port& p, int baud, const std::function<void()>& found);
    void play(const std::string& path);
    imdk::NmeaParser::Event feed(char c);
    void on_l1s(const imdk::L1sFrame& frame);
    void set_state(LinkInfo::State s, const std::string& port, int baud);
    bool interrupted();  // the user wants another source

    bool cap_ = false;
    std::mutex mutex_;
    LinkInfo info_;
    std::vector<Report> reports_;
    std::string wanted_;  // the recording to play
    bool changed_ = false;
    // Only for the task.
    imdk::NmeaParser parser_;
    imdk::UbxParser ubx_;
    imdk::UbxL1sSetup setup_;     // turns L1S on in a u-blox receiver
    imdk::CasicL1sSetup casic_;   // and in an AT6668
    imdk::L1sDecoder decoder_;
    std::string reply_;
};
