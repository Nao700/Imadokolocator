// What the screen shows. The parts that touch the hardware fill it in.
#pragma once

#include <cstdint>
#include <string>

#include "alert_log.h"
#include "imdk/nmea.h"
#include "places.h"

struct LinkInfo {
    enum class State {
        Searching,  // trying the ports and their speeds
        Receiving,  // valid NMEA is arriving
        Silent,     // it stopped arriving
        Replaying,  // a recording from the card
    };
    State state = State::Searching;
    std::string port;  // "Cap", "Grove" or the name of the recording
    int baud = 0;
    imdk::Fix fix;
    bool had_fix = false;
    uint32_t fix_ms = 0;     // of the last valid position
    bool l1s_ready = false;  // the receiver was asked for L1S and agreed
    bool l1s_old_chip = false;  // it would need newer firmware for L1S
    std::string chip;        // the firmware version of an AT6668
    bool had_l1s = false;
    uint32_t l1s_ms = 0;     // of the last L1S message of any kind
};

struct Settings {
    Query query;
    int brightness = 2;  // 0 to 3
    int volume = 2;      // 0 to 3, 0: silent
    bool light = false;
    bool everywhere = false;  // notify of reports for elsewhere too
};

struct CardInfo {
    bool mounted = false, muni = false, parks = false, pota = false;
    uint32_t sota = 0;
};

struct Model {
    uint32_t now = 0;
    LinkInfo link;
    CardInfo card;
    Place place;
    bool place_replayed = false;
    AlertLog alerts;
    Settings settings;
    bool sound_ok = true;  // the sound output answered as it should
    int battery = -1;  // percent, -1: unknown

    // The receiver has a position now, and it is the one that is shown.
    bool live() const {
        const bool replaying = link.state == LinkInfo::State::Replaying;
        return place.known && place_replayed == replaying && link.fix.valid && link.had_fix && now - link.fix_ms < 5000;
    }
};

// "12/25 17:53" in Japan; empty while the time is unknown. The date can be missing.
std::string japan_time(const imdk::Fix& f);
