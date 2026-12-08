// main.c - ASL glove firmware (Pico 2 W): start-up and main loop only
//
// Hardware: 5 flex sensors on an ADS7830 ADC + BNO085 IMU + SSD1306 OLED, sharing I2C0.
// Output: letters as Bluetooth LE keyboard input ("ASL Glove"), plus USB serial.
// Behaviour (modes, calibration, letter recognition) lives in app_state_machine.
// Everything you are likely to tune is in config.h.
//
// Files (src/ ...):
//   main.c, config.h                       start-up + every setting
//   app/app_state_machine.*                ASL keyboard / mouse / calibration states
//   recognition/gesture_classifier.*       distance -> closest -> threshold -> stable
//   devices/flex/   ads7830.*              ADC driver
//                   flex_sensors.*         flex calibration / normalise / filter
//   devices/imu/    bno08x.*, imu.*, sh2/  BNO085 IMU, required (from Alex's repo; see imu_config.h)
//   devices/oled/   ssd1306.*, font5x7.h   OLED driver (sends one page per loop pass)
//                   glove_display.*        what the OLED shows in each mode
//   devices/ble/    ble_hid.*              Bluetooth LE keyboard + mouse (from Alex's repo)
//   devices/board/  button.*, status_led.* debounced buttons, non-blocking LED patterns
//
// Serial output: lines starting with '#' are messages; in CSV mode every
// other line is data (numpy.loadtxt(..., comments='#') skips the messages).

#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/i2c.h"
#include "pico/cyw43_arch.h"

#include "config.h"
#include "ads7830.h"
#include "flex_sensors.h"
#include "gesture_classifier.h"
#include "imu.h"
#include "ble_hid.h"
#include "button.h"
#include "status_led.h"
#include "ssd1306.h"
#include "glove_display.h"
#include "app_state_machine.h"

// All modules live here; static so they are not on the (small) stack.
static ads7830_t            adc;
static flex_sensors_t       flex;
static gesture_classifier_t classifier;
static imu_data_t           imu;
static status_led_t         led;
static ssd1306_t            oled;
static glove_display_t      display;
static button_t             cal_button;
static button_t             mode_button;
static app_t                app;

// Sets up the shared I2C bus once. The ADS7830, BNO085 and OLED drivers all use it.
static void init_i2c_bus(void)
{
    i2c_init(I2C_PORT, I2C_BAUD);
    gpio_set_function(I2C_SDA_PIN, GPIO_FUNC_I2C);
    gpio_set_function(I2C_SCL_PIN, GPIO_FUNC_I2C);
    gpio_pull_up(I2C_SDA_PIN);
    gpio_pull_up(I2C_SCL_PIN);
}

// Prints the address of every device that answers on the I2C bus, so a
// missing or mis-addressed board is easy to spot. Expected: 0x48 (ADS7830),
// 0x4A (BNO085). Start-up only.
static void scan_i2c_bus(void)
{
    printf("# I2C devices found:");
    int found = 0;
    for (uint8_t addr = 0x08; addr < 0x78; addr++) {   // 0x00-0x07 / 0x78+ are reserved
        uint8_t dummy;
        if (i2c_read_timeout_us(I2C_PORT, addr, &dummy, 1, false, 2000) == 1) {
            printf(" 0x%02X", addr);
            found++;
        }
    }
    printf(found ? "\n" : " none - check SDA/SCL wiring and power\n");
    printf("# (an SSD1306 OLED may not show up in this read-based scan; it is checked separately)\n");
}

// Non-blocking periodic timer. Returns true once per period. If the loop fell
// far behind, it restarts the schedule instead of firing many times to catch up.
static bool period_elapsed(absolute_time_t *next, uint32_t period_us)
{
    if (!time_reached(*next))
        return false;
    *next = delayed_by_us(*next, period_us);
    if (time_reached(*next))
        *next = make_timeout_time_us(period_us);
    return true;
}

int main(void)
{
    stdio_init_all();

    // The Pico 2 W LED is wired to the CYW43 wireless chip, so it must be started first.
    if (cyw43_arch_init()) {
        printf("# CYW43 init failed\n");
        return -1;
    }
    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1);   // LED on = starting
    cyw43_arch_gpio_put(CYW43_WL_GPIO_SMPS_PIN, 1);  // low-ripple mode for the 3.3 V regulator

    // Bluetooth runs by itself in the background from here on, so the glove
    // can be paired even while start-up below waits for a sensor.
    ble_hid_init();

    sleep_ms(2000);   // let the USB serial port connect (start-up only)

    // Fill in every module's struct (no hardware access yet).
    ads7830_setup(&adc, I2C_PORT, ADS7830_DEFAULT_ADDRESS);
    flex_setup(&flex, &adc, FINGER_CHANNELS);
    gesture_setup(&classifier, GESTURE_TEMPLATES,
                  (uint8_t)(sizeof(GESTURE_TEMPLATES) / sizeof(GESTURE_TEMPLATES[0])));
    status_led_init(&led);
    ssd1306_setup(&oled, I2C_PORT, DISPLAY_WIDTH, DISPLAY_HEIGHT);
    glove_display_setup(&display, &oled);
    app_setup(&app, &adc, &flex, &classifier, &led, &display, &imu);

    init_i2c_bus();
    scan_i2c_bus();
    button_init(&cal_button, CAL_BUTTON_PIN, BUTTON_DEBOUNCE_TICKS);
    button_init(&mode_button, MODE_BUTTON_PIN, BUTTON_DEBOUNCE_TICKS);

    // OLED (optional): shows start-up progress, then the app's screens.
    if (glove_display_begin(&display))
        printf("# OLED ready at 0x%02X\n", oled.address);
    else
        printf("# WARNING: no OLED at 0x%02X or 0x%02X - continuing without it\n",
               DISPLAY_ADDRESS, DISPLAY_ALT_ADDRESS);
    glove_display_show_boot(&display, "starting...", "", "");

    // Flex sensors (required).
    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        if (!flex_set_calibration(&flex, f, FLEX_CALIBRATION[f].straight, FLEX_CALIBRATION[f].bent))
            printf("# WARNING: invalid hard-coded calibration for finger %u\n", f);
    }
    while (!flex_init(&flex)) {
        glove_display_show_boot(&display, "ADC NOT FOUND", "check wiring", "retrying...");
        printf("# ADS7830 not responding at 0x%02X - check wiring/power (or FINGER_CHANNELS). Retrying...\n",
               ADS7830_DEFAULT_ADDRESS);
        sleep_ms(1000);
    }
    printf("# ADS7830 ready\n");

    // IMU (required): wait for it like the ADC. Nothing else runs until it answers.
    const bno08x_config_t imu_config = {
        .i2c     = I2C_PORT,
        .sda_pin = I2C_SDA_PIN,
        .scl_pin = I2C_SCL_PIN,
        .rst_pin = IMU_RST_PIN,
        .baud    = I2C_BAUD,
        .addr    = IMU_ADDRESS,
    };
    while (!imu_init(&imu, &imu_config)) {
        glove_display_show_boot(&display, "IMU NOT FOUND", "glove paused", "retrying...");
        printf("# IMU not responding at 0x%02X - glove paused. Check wiring/power/RST (GP%u). Retrying...\n",
               IMU_ADDRESS, IMU_RST_PIN);
        sleep_ms(1000);
    }

    glove_display_show_boot(&display, "ADC OK", "IMU OK", "");
    // Leave the start-up result on screen for a moment, but keep reading the
    // IMU meanwhile: a gap longer than IMU_TIMEOUT_MS would count as IMU lost.
    absolute_time_t boot_screen_until = make_timeout_time_ms(1000);
    while (!time_reached(boot_screen_until))
        imu_update(&imu);

    app_begin(&app);

    absolute_time_t next_tick = make_timeout_time_us(TICK_PERIOD_US);

    while (true) {
        // Drain IMU reports as they arrive (it sends ~300 per second).
        imu_update(&imu);

        // 100 Hz: buttons + sensors + state machine.
        if (period_elapsed(&next_tick, TICK_PERIOD_US)) {
            bool cal  = button_was_pressed(&cal_button);    // poll both every tick (debounce)
            bool mode = button_was_pressed(&mode_button);
            app_event_t ev = cal  ? EVENT_CAL_BUTTON
                           : mode ? EVENT_MODE_BUTTON
                                  : EVENT_NONE;
            app_tick(&app, ev);
        }

        status_led_update(&led);
        glove_display_service(&display);   // draws changes, sends one page per pass

        // Serial keys (non-blocking: returns immediately if nothing is waiting).
        int key = getchar_timeout_us(0);
        if (key != PICO_ERROR_TIMEOUT)
            app_handle_key(&app, key);
    }
}
