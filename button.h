// button.h - Debounced momentary push button (GPIO -> button -> GND)
//
// Uses the internal pull-up, so the pin reads 1 when released and 0 when
// pressed. Call button_was_pressed() once per fixed tick (e.g. every 10 ms);
// it returns true ONCE per press, after the button has read "pressed" for
// `debounce_samples` ticks in a row. The button must be released before it
// can trigger again, so holding it down counts as one press.
#ifndef BUTTON_H
#define BUTTON_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t pin;
    uint8_t debounce_samples;
    uint8_t pressed_count;
    bool    already_handled;
} button_t;

// Sets up the GPIO (input + pull-up).
void button_init(button_t *b, uint8_t pin, uint8_t debounce_samples);
bool button_was_pressed(button_t *b);

#endif
