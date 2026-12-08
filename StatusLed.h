// StatusLed.h - Non-blocking blink patterns on the Pico 2 W on-board LED
//
// The LED is wired to the CYW43 wireless chip, so cyw43_arch_init() must have
// been called first. Call update() on every main-loop pass; it never sleeps.
//
//   setPattern(on, off)          repeating blink (off = 0 -> solid on, on = 0 -> off)
//   flash(on, off, duration)     temporary pattern for `duration` ms, then back
//                                to the repeating pattern (e.g. "done" / "error")
#pragma once

#include <stdint.h>
#include "pico/time.h"

class StatusLed {
public:
    StatusLed();

    void setPattern(uint32_t on_ms, uint32_t off_ms);
    void flash(uint32_t on_ms, uint32_t off_ms, uint32_t duration_ms);
    void update();

private:
    void write(bool on);

    uint32_t baseOn_, baseOff_;        // repeating pattern
    uint32_t flashOn_, flashOff_;      // temporary pattern
    bool     flashing_;
    absolute_time_t flashEnd_;

    bool            ledOn_;
    bool            written_;          // false until the LED has been written once
    absolute_time_t nextToggle_;
};
