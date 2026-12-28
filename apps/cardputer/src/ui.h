// The pages on the screen of 240 x 135, and the keys. Knows nothing about the
// hardware, so tests/cardputer/ui_shots.cpp draws the same pages on a PC.
#pragma once

#include <M5GFX.h>

#include <string>
#include <vector>

#include "model.h"

class Ui {
public:
    // What the app has to do after a key.
    enum class Action { None, Settings, Replay, SoundTest };
    enum Key : char { Up = ';', Down = '.', Left = ',', Right = '/', Enter = '\r', Back = '`', Tab = '\t' };

    Action key(char c, Model& m);
    void show_alert(const Alert& a);  // on top of everything, until a key is pressed
    void draw(lgfx::LovyanGFX& g, const Model& m);

private:
    enum Page { kPlace, kAround, kAlerts, kReceiver, kPages };
    struct Palette {
        uint32_t back, text, sub, dim, line, select, good, wait, bad;
    };

    const Palette& colors(const Model& m) const;
    void header(lgfx::LovyanGFX& g, const Model& m);
    void draw_place(lgfx::LovyanGFX& g, const Model& m);
    void draw_around(lgfx::LovyanGFX& g, const Model& m);
    void draw_alerts(lgfx::LovyanGFX& g, const Model& m);
    void draw_receiver(lgfx::LovyanGFX& g, const Model& m);
    void draw_reader(lgfx::LovyanGFX& g, const Model& m);
    void read(const std::string& title, const std::string& text);  // opens the reader
    int rows(const Model& m) const;

    int page_ = kPlace;
    int selected_ = 0, first_ = 0;
    // Shows a long text; closed when the title is empty.
    struct {
        std::string title, text;
        int first = 0;
        bool more = false;
        int level = -1;  // of the alert, -1: not an alert
    } reader_;
};
