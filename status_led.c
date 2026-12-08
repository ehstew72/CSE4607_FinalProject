// status_led.c - Non-blocking blink patterns on the Pico 2 W on-board LED
#include "status_led.h"

#include "pico/cyw43_arch.h"

void status_led_init(status_led_t *led)
{
    led->base_on     = 500;
    led->base_off    = 500;
    led->flash_on    = 0;
    led->flash_off   = 0;
    led->flashing    = false;
    led->flash_end   = nil_time;
    led->led_on      = false;
    led->written     = false;
    led->next_toggle = nil_time;
}

static void write_led(status_led_t *led, bool on)
{
    // Only talk to the CYW43 chip when the state actually changes.
    if (!led->written || on != led->led_on) {
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, on);
        led->led_on  = on;
        led->written = true;
    }
}

void status_led_set_pattern(status_led_t *led, uint32_t on_ms, uint32_t off_ms)
{
    led->base_on  = on_ms;
    led->base_off = off_ms;
    if (!led->flashing)
        led->next_toggle = get_absolute_time();   // apply right away
}

void status_led_flash(status_led_t *led, uint32_t on_ms, uint32_t off_ms, uint32_t duration_ms)
{
    led->flash_on    = on_ms;
    led->flash_off   = off_ms;
    led->flashing    = true;
    led->flash_end   = make_timeout_time_ms(duration_ms);
    led->led_on      = false;                 // start the flash with the LED turning on
    led->written     = false;
    led->next_toggle = get_absolute_time();
}

void status_led_update(status_led_t *led)
{
    if (led->flashing && time_reached(led->flash_end)) {
        led->flashing    = false;
        led->next_toggle = get_absolute_time();
    }

    uint32_t on  = led->flashing ? led->flash_on  : led->base_on;
    uint32_t off = led->flashing ? led->flash_off : led->base_off;

    if (off == 0) { write_led(led, true);  return; }   // solid on
    if (on  == 0) { write_led(led, false); return; }   // solid off

    if (!time_reached(led->next_toggle))
        return;

    bool next = !(led->written && led->led_on);
    write_led(led, next);
    led->next_toggle = make_timeout_time_ms(next ? on : off);
}
