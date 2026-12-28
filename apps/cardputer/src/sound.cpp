#include "sound.h"

#include <Arduino.h>
#include <M5Cardputer.h>
#include <driver/gpio.h>
#include <driver/i2s_std.h>

#include <cmath>
#include <cstdio>

namespace {
constexpr gpio_num_t kClock = GPIO_NUM_41, kSide = GPIO_NUM_43, kData = GPIO_NUM_42;
constexpr int kRate = 48000;
constexpr uint8_t kChip = 0x18;
constexpr uint32_t kFreq = 100000;

bool write(uint8_t reg, uint8_t value) { return M5.In_I2C.writeRegister8(kChip, reg, value, kFreq); }
uint8_t read(uint8_t reg) { return M5.In_I2C.readRegister8(kChip, reg, kFreq); }
}  // namespace

// M5Unified sets up the chip once, before its clock runs, does not look at the answer, and leaves the other registers
// as the last firmware left them: a restart from Launcher does not reset the chip.
bool SoundOutput::start_chip() {
    // Way 3 sends 64 clocks per sample instead of 32, so the chip multiplies them by 4 instead of 8.
    const bool fast = way_ == 3;
    const uint8_t values[][2] = {
        {0x01, 0xB5},                                   // runs on the bit clock
        {0x02, static_cast<uint8_t>(fast ? 0x10 : 0x18)},
        {0x03, 0x10}, {0x04, 0x10}, {0x05, 0x00},
        {0x09, static_cast<uint8_t>(way_ == 1 ? 0x00 : fast ? 0x10 : 0x0C)},  // 24, 32 or 16 bits
        {0x0B, 0x00}, {0x0C, 0x00}, {0x10, 0x1F}, {0x11, 0x7F},
        {0x0D, 0x01}, {0x0E, static_cast<uint8_t>(way_ == 1 ? 0x6A : 0x02)}, {0x12, 0x00}, {0x13, 0x10},  // power, the output driver
        {0x31, 0x00},                                                         // not muted
        {0x32, static_cast<uint8_t>(fast ? 0xD3 : 0xBF)},                     // +10 dB, 0 dB
        {0x37, 0x08},
    };
    for (int i = 0; i < 3; ++i) {
        bool ok = write(0x00, 0x1F);  // every register back to its default
        delay(20);
        ok &= write(0x00, 0x00);
        ok &= write(0x00, 0x80);
        for (const auto& v : values) ok &= write(v[0], v[1]);
        for (const auto& v : values) ok &= read(v[0]) == v[1];
        if (ok) return true;
    }
    return false;
}

bool SoundOutput::begin(bool adv, int way) {
    adv_ = adv;
    end_own();
    M5.Speaker.end();
    way_ = way < 1 || way > kWays ? 1 : way;
    bool ok;
    if (way_ == 1) {
        M5.Speaker.setVolume(0);
        ok = M5.Speaker.begin() && M5.Speaker.tone(1000, 50);  // starts the clock, which the chip needs
        const uint32_t start = millis();
        while (ok && M5.Speaker.isPlaying() && millis() - start < 500) delay(5);
        ok = ok && !M5.Speaker.isPlaying();
    } else {
        ok = begin_own();
        delay(20);
    }
    if (adv_) ok = start_chip() && ok;
    delay(60);  // the chip takes a while to come up
    return ok;
}

bool SoundOutput::begin_own() {
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    channel.auto_clear = true;  // silence between the sounds, with the clock running
    i2s_chan_handle_t handle = nullptr;
    if (i2s_new_channel(&channel, &handle, nullptr) != ESP_OK) return false;
    i2s_std_config_t config = {};
    config.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(kRate);
    config.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
    if (way_ == 3) config.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
    config.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    config.gpio_cfg.bclk = kClock;
    config.gpio_cfg.ws = kSide;
    config.gpio_cfg.dout = kData;
    config.gpio_cfg.din = I2S_GPIO_UNUSED;
    if (i2s_channel_init_std_mode(handle, &config) != ESP_OK || i2s_channel_enable(handle) != ESP_OK) {
        i2s_del_channel(handle);
        return false;
    }
    if (!task_started_) task_started_ = xTaskCreatePinnedToCore(task, "sound", 4096, this, 4, nullptr, 1) == pdPASS;
    channel_ = handle;
    return task_started_;
}

void SoundOutput::end_own() {
    if (!channel_) return;
    const i2s_chan_handle_t handle = static_cast<i2s_chan_handle_t>(channel_);
    channel_ = nullptr;
    left_ms_ = 0;
    while (writing_) delay(1);
    i2s_channel_disable(handle);
    i2s_del_channel(handle);
}

void SoundOutput::task(void* self) { static_cast<SoundOutput*>(self)->run(); }

void SoundOutput::run() {
    static const float kLoud[] = {0, 0.18f, 0.44f, 0.95f};
    constexpr int kFrames = kRate / 200;  // 5 ms
    static int32_t wide[kFrames * 2];
    static int16_t narrow[kFrames * 2];
    float phase = 0;
    for (;;) {
        writing_ = true;  // before looking at channel_, so that end_own() waits
        const i2s_chan_handle_t handle = static_cast<i2s_chan_handle_t>(channel_);
        if (!handle || left_ms_ <= 0) {
            writing_ = false;
            phase = 0;
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        const float step = 6.2831853f * hz_ / kRate, loud = kLoud[level_] * 32767;
        for (int i = 0; i < kFrames; ++i) {
            const int16_t v = static_cast<int16_t>(sinf(phase) * loud);
            narrow[i * 2] = narrow[i * 2 + 1] = v;
            wide[i * 2] = wide[i * 2 + 1] = static_cast<int32_t>(v) * 65536;
            phase += step;
            if (phase > 6.2831853f) phase -= 6.2831853f;
        }
        size_t done = 0;
        const bool fast = way_ == 3;
        i2s_channel_write(handle, fast ? static_cast<const void*>(wide) : narrow, fast ? sizeof wide : sizeof narrow, &done, 200);
        writing_ = false;
        left_ms_ = left_ms_ - 5;
    }
}

void SoundOutput::tone(int hz, int ms) {
    if (way_ == 1) {
        static const uint8_t kLoud[] = {0, 110, 170, 255};
        M5.Speaker.setVolume(kLoud[level_]);
        M5.Speaker.tone(hz, ms);
        return;
    }
    if (!channel_) return;
    hz_ = hz;
    left_ms_ = ms;
}

bool SoundOutput::playing() const { return way_ == 1 ? M5.Speaker.isPlaying() : left_ms_ > 0; }

std::string SoundOutput::measure() {
    const gpio_num_t pins[] = {kClock, kSide, kData};
    int moves[3] = {}, before[3];
    for (int i = 0; i < 3; ++i) {
        gpio_input_enable(pins[i]);  // looking at a pin does not change what is sent on it
        before[i] = gpio_get_level(pins[i]);
    }
    for (int n = 0; n < 20000; ++n) {
        for (int i = 0; i < 3; ++i) {
            const int now = gpio_get_level(pins[i]);
            moves[i] += now != before[i];
            before[i] = now;
        }
    }
    std::string s = "信号 ";
    for (int m : moves) s += m > 20 ? "○" : "×";
    if (adv_) {
        char chip[48];
        std::snprintf(chip, sizeof chip, "　チップ %02X%02X %02X %02X %02X", read(0xFD), read(0xFE), read(0x00), read(0x12), read(0x32));
        s += chip;
    }
    return s;
}
