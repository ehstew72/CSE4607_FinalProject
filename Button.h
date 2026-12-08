// Button.h - Debounced momentary push button (GPIO -> button -> GND)
//
// Uses the internal pull-up, so the pin reads 1 when released and 0 when
// pressed. Call wasPressed() once per fixed tick (e.g. every 10 ms); it
// returns true ONCE per press, after the button has read "pressed" for
// `debounceSamples` ticks in a row. The button must be released before it
// can trigger again, so holding it down counts as one press.
#pragma once

#include <stdint.h>

class Button {
public:
    Button(uint8_t pin, uint8_t debounceSamples = 3);

    void init();
    bool wasPressed();

private:
    uint8_t pin_;
    uint8_t debounceSamples_;
    uint8_t pressedCount_;
    bool    alreadyHandled_;
};
