// StatusLed.cpp - Non-blocking blink patterns on the Pico 2 W on-board LED
#include "StatusLed.h"

#include "pico/cyw43_arch.h"

StatusLed::StatusLed()
    : baseOn_(500), baseOff_(500), flashOn_(0), flashOff_(0), flashing_(false),
      flashEnd_(nil_time), ledOn_(false), written_(false), nextToggle_(nil_time)
{
}

void StatusLed::write(bool on)
{
    // Only talk to the CYW43 chip when the state actually changes.
    if (!written_ || on != ledOn_) {
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, on);
        ledOn_   = on;
        written_ = true;
    }
}

void StatusLed::setPattern(uint32_t on_ms, uint32_t off_ms)
{
    baseOn_  = on_ms;
    baseOff_ = off_ms;
    if (!flashing_)
        nextToggle_ = get_absolute_time();   // apply right away
}

void StatusLed::flash(uint32_t on_ms, uint32_t off_ms, uint32_t duration_ms)
{
    flashOn_    = on_ms;
    flashOff_   = off_ms;
    flashing_   = true;
    flashEnd_   = make_timeout_time_ms(duration_ms);
    ledOn_      = false;                     // start the flash with the LED turning on
    written_    = false;
    nextToggle_ = get_absolute_time();
}

void StatusLed::update()
{
    if (flashing_ && time_reached(flashEnd_)) {
        flashing_   = false;
        nextToggle_ = get_absolute_time();
    }

    uint32_t on  = flashing_ ? flashOn_  : baseOn_;
    uint32_t off = flashing_ ? flashOff_ : baseOff_;

    if (off == 0) { write(true);  return; }   // solid on
    if (on  == 0) { write(false); return; }   // solid off

    if (!time_reached(nextToggle_))
        return;

    bool next = !(written_ && ledOn_);
    write(next);
    nextToggle_ = make_timeout_time_ms(next ? on : off);
}
