// The speaker. Drives the sound output in one of several ways, because M5Unified's own stayed silent on a real
// Cardputer ADV; test() plays them one after the other.
#pragma once

#include <cstdint>
#include <string>

class SoundOutput {
public:
    static constexpr int kWays = 3;  // 1: M5Unified, 2: own output, 3: own output with a faster clock and more gain

    // `adv`: has the audio chip (ES8311) of the Cardputer ADV. True when everything answered as it should.
    bool begin(bool adv, int way);
    void set_volume(int level) { level_ = level & 3; }  // 0: silent
    void tone(int hz, int ms);
    bool playing() const;

    // What was measured at the audio pins during a sound, and in the audio chip. For the test page.
    std::string measure();

private:
    static void task(void* self);
    [[noreturn]] void run();
    bool begin_own();
    void end_own();
    bool start_chip();

    bool adv_ = false;
    int way_ = 0, level_ = 0;
    bool task_started_ = false;
    void* volatile channel_ = nullptr;  // i2s_chan_handle_t
    volatile int hz_ = 0, left_ms_ = 0;
    volatile bool writing_ = false;
};
