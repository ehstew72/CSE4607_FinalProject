// button.c - Debounced momentary push button
#include "button.h"

#include "pico/stdlib.h"

void button_init(button_t *b, uint8_t pin, uint8_t debounce_samples)
{
    b->pin              = pin;
    b->debounce_samples = debounce_samples ? debounce_samples : 1;
    b->pressed_count    = 0;
    b->already_handled  = false;

    gpio_init(pin);
    gpio_set_dir(pin, GPIO_IN);
    gpio_pull_up(pin);
}

bool button_was_pressed(button_t *b)
{
    // A mechanical button's contacts bounce for a few milliseconds, which
    // would otherwise look like several presses. Requiring several steady
    // "pressed" readings in a row ignores the bounce.
    bool pressed = !gpio_get(b->pin);   // pulled to GND = 0 = pressed

    if (!pressed) {
        b->pressed_count   = 0;
        b->already_handled = false;
        return false;
    }

    if (b->pressed_count < b->debounce_samples)
        b->pressed_count++;

    if (b->pressed_count >= b->debounce_samples && !b->already_handled) {
        b->already_handled = true;
        return true;
    }
    return false;
}
