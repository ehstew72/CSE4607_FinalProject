// Button.cpp - Debounced momentary push button
#include "Button.h"

#include "pico/stdlib.h"

Button::Button(uint8_t pin, uint8_t debounceSamples)
    : pin_(pin), debounceSamples_(debounceSamples ? debounceSamples : 1),
      pressedCount_(0), alreadyHandled_(false)
{
}

void Button::init()
{
    gpio_init(pin_);
    gpio_set_dir(pin_, GPIO_IN);
    gpio_pull_up(pin_);
}

bool Button::wasPressed()
{
    // A mechanical button's contacts bounce for a few milliseconds, which
    // would otherwise look like several presses. Requiring several steady
    // "pressed" readings in a row ignores the bounce.
    bool pressed = !gpio_get(pin_);   // pulled to GND = 0 = pressed

    if (!pressed) {
        pressedCount_   = 0;
        alreadyHandled_ = false;
        return false;
    }

    if (pressedCount_ < debounceSamples_)
        pressedCount_++;

    if (pressedCount_ >= debounceSamples_ && !alreadyHandled_) {
        alreadyHandled_ = true;
        return true;
    }
    return false;
}
