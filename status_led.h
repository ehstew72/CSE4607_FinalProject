// status_led.h - Non-blocking blink patterns on the Pico 2 W on-board LED
//
// The LED is wired to the CYW43 wireless chip, so cyw43_arch_init() must have
// been called first. Call status_led_update() on every main-loop pass; it never sleeps.
//
//   status_led_set_pattern(on, off)        repeating blink (off = 0 -> solid on, on = 0 -> off)
//   status_led_flash(on, off, duration)    temporary pattern for `duration` ms, then back
//                                          to the repeating pattern (e.g. "done" / "error")
#ifndef STATUS_LED_H
#define STATUS_LED_H

#include <stdbool.h>
#include <stdint.h>
#include "pico/time.h"

typedef struct {
    uint32_t        base_on, base_off;     // repeating pattern
    uint32_t        flash_on, flash_off;   // temporary pattern
    bool            flashing;
    absolute_time_t flash_end;
    bool            led_on;
    bool            written;               // false until the LED has been written once
    absolute_time_t next_toggle;
} status_led_t;

void status_led_init(status_led_t *led);   // no hardware access
void status_led_set_pattern(status_led_t *led, uint32_t on_ms, uint32_t off_ms);
void status_led_flash(status_led_t *led, uint32_t on_ms, uint32_t off_ms, uint32_t duration_ms);
void status_led_update(status_led_t *led);

#endif
