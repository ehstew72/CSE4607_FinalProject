// main.cpp - ASL glove firmware (Pico 2 W): start-up and main loop only
//
// Hardware: 5 flex sensors on an ADS7830 ADC + BNO085 IMU + SSD1306 OLED, sharing I2C0.
// Behaviour (modes, calibration, letter recognition) lives in AppStateMachine.
// Everything you are likely to tune is in config.h.
//
//   ADS7830.*              ADC driver
//   FlexSensors.*          flex calibration / normalise / filter
//   bno08x.*, imu.*, sh2/  BNO085 IMU (from Alex's repo; see imu_config.h)
//   GestureClassifier.*    distance -> closest -> threshold -> stable
//   AppStateMachine.*      ASL keyboard / mouse / calibration states
//   Button.*, StatusLed.*  debounced buttons, non-blocking LED patterns
//   Ssd1306.*, Font5x7.h   OLED driver (sends one page per loop pass)
//   GloveDisplay.*         what the OLED shows in each mode
//
// Serial output: lines starting with '#' are messages; in CSV mode every
// other line is data (numpy.loadtxt(..., comments='#') skips the messages).

#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/i2c.h"
#include "pico/cyw43_arch.h"

#include "config.h"
#include "ADS7830.h"
#include "FlexSensors.h"
#include "GestureClassifier.h"
#include "imu.h"
#include "Button.h"
#include "StatusLed.h"
#include "Ssd1306.h"
#include "GloveDisplay.h"
#include "AppStateMachine.h"

static ADS7830           adc(I2C_PORT, ADS7830::DEFAULT_ADDRESS);
static FlexSensors       flexSensors(adc, FINGER_CHANNELS);
static GestureClassifier classifier(GESTURE_TEMPLATES,
                                    sizeof(GESTURE_TEMPLATES) / sizeof(GESTURE_TEMPLATES[0]));
static imu_data_t        imu = {};
static StatusLed         led;
static Ssd1306           oled(I2C_PORT, DISPLAY_WIDTH, DISPLAY_HEIGHT);
static GloveDisplay      display(oled);
static Button            calButton(CAL_BUTTON_PIN, BUTTON_DEBOUNCE_TICKS);
static Button            modeButton(MODE_BUTTON_PIN, BUTTON_DEBOUNCE_TICKS);
static AppStateMachine   app(adc, flexSensors, classifier, led, display, imu);

// Sets up the shared I2C bus once. The ADS7830 and BNO085 drivers both use it.
static void initI2CBus()
{
    i2c_init(I2C_PORT, I2C_BAUD);
    gpio_set_function(I2C_SDA_PIN, GPIO_FUNC_I2C);
    gpio_set_function(I2C_SCL_PIN, GPIO_FUNC_I2C);
    gpio_pull_up(I2C_SDA_PIN);
    gpio_pull_up(I2C_SCL_PIN);
}

// Prints the address of every device that answers on the I2C bus, so a
// missing or mis-addressed board is easy to spot. Expected: 0x3C/0x3D (OLED),
// 0x48 (ADS7830), 0x4A (BNO085). Start-up only.
static void scanI2CBus()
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
static bool periodElapsed(absolute_time_t &next, uint32_t period_us)
{
    if (!time_reached(next))
        return false;
    next = delayed_by_us(next, period_us);
    if (time_reached(next))
        next = make_timeout_time_us(period_us);
    return true;
}

int main()
{
    stdio_init_all();

    // The Pico 2 W LED is wired to the CYW43 wireless chip, so it must be started first.
    if (cyw43_arch_init()) {
        printf("# CYW43 init failed\n");
        return -1;
    }
    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1);   // LED on = starting
    cyw43_arch_gpio_put(CYW43_WL_GPIO_SMPS_PIN, 1);  // low-ripple mode for the 3.3 V regulator

    sleep_ms(2000);   // let the USB serial port connect (start-up only)

    initI2CBus();
    scanI2CBus();
    calButton.init();
    modeButton.init();

    // OLED (optional): shows start-up progress, then the app's screens.
    if (display.begin())
        printf("# OLED ready at 0x%02X\n", oled.address());
    else
        printf("# WARNING: no OLED at 0x%02X or 0x%02X - continuing without it\n",
               DISPLAY_ADDRESS, DISPLAY_ALT_ADDRESS);
    display.showBoot("starting...", "", "");

    // Flex sensors (required).
    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        if (!flexSensors.setCalibration(f, FLEX_CALIBRATION[f].straight, FLEX_CALIBRATION[f].bent))
            printf("# WARNING: invalid hard-coded calibration for finger %u\n", f);
    }
    while (!flexSensors.init()) {
        display.showBoot("ADC NOT FOUND", "check wiring", "retrying...");
        printf("# ADS7830 not responding at 0x%02X - check wiring/power (or FINGER_CHANNELS). Retrying...\n",
               ADS7830::DEFAULT_ADDRESS);
        sleep_ms(1000);
    }
    printf("# ADS7830 ready\n");

    // IMU (optional): if it does not answer, the glove runs on flex sensors only.
    const bno08x_config_t imuConfig = {
        I2C_PORT, I2C_SDA_PIN, I2C_SCL_PIN, IMU_RST_PIN, I2C_BAUD, IMU_ADDRESS,
    };
    bool imuPresent = imu_init(&imuConfig, IMU_INIT_ATTEMPTS);
    if (!imuPresent)
        printf("# WARNING: no IMU - continuing with flex sensors only\n");

    display.showBoot("ADC OK", imuPresent ? "IMU OK" : "NO IMU (flex only)", "");
    sleep_ms(1000);   // leave the start-up result on screen for a moment

    app.begin(imuPresent);

    absolute_time_t nextTick = make_timeout_time_us(TICK_PERIOD_US);

    while (true) {
        // Drain IMU reports as they arrive (it sends ~300 per second).
        if (imuPresent)
            imu_update(&imu);

        // 100 Hz: buttons + sensors + state machine.
        if (periodElapsed(nextTick, TICK_PERIOD_US)) {
            bool cal  = calButton.wasPressed();     // poll both every tick (debounce)
            bool mode = modeButton.wasPressed();
            AppStateMachine::Event ev = cal  ? AppStateMachine::Event::CAL_BUTTON
                                      : mode ? AppStateMachine::Event::MODE_BUTTON
                                             : AppStateMachine::Event::NONE;
            app.tick(ev);
        }

        led.update();
        display.service();   // draws changes, sends one page per pass

        // Serial keys (non-blocking: returns immediately if nothing is waiting).
        int key = getchar_timeout_us(0);
        if (key != PICO_ERROR_TIMEOUT)
            app.handleKey(key);
    }
}
