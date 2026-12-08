// main.cpp - ASL glove firmware (Pico 2 W): start-up and main loop only
//
// Hardware: 5 flex sensors on an ADS7830 ADC + BNO085 IMU, sharing I2C0.
// Behaviour (modes, calibration, letter recognition) lives in AppStateMachine.
// Everything you are likely to tune is in config.h.
//
//   ADS7830.*              ADC driver
//   FlexSensors.*          flex calibration / normalise / filter
//   bno08x.*, imu.*, sh2/  BNO085 IMU (from Alex's repo; see imu_config.h)
//   GestureClassifier.*    distance -> closest -> threshold -> stable
//   AppStateMachine.*      ASL keyboard / mouse / calibration states
//   Button.*, StatusLed.*  debounced buttons, non-blocking LED patterns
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
#include "AppStateMachine.h"

static ADS7830           adc(I2C_PORT, ADS7830::DEFAULT_ADDRESS);
static FlexSensors       flexSensors(adc, FINGER_CHANNELS);
static GestureClassifier classifier(GESTURE_TEMPLATES,
                                    sizeof(GESTURE_TEMPLATES) / sizeof(GESTURE_TEMPLATES[0]));
static imu_data_t        imu = {};
static StatusLed         led;
static Button            calButton(CAL_BUTTON_PIN, BUTTON_DEBOUNCE_TICKS);
static Button            modeButton(MODE_BUTTON_PIN, BUTTON_DEBOUNCE_TICKS);
static AppStateMachine   app(adc, flexSensors, classifier, led, imu);

// Sets up the shared I2C bus once. The ADS7830 and BNO085 drivers both use it.
static void initI2CBus()
{
    i2c_init(I2C_PORT, I2C_BAUD);
    gpio_set_function(I2C_SDA_PIN, GPIO_FUNC_I2C);
    gpio_set_function(I2C_SCL_PIN, GPIO_FUNC_I2C);
    gpio_pull_up(I2C_SDA_PIN);
    gpio_pull_up(I2C_SCL_PIN);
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
    calButton.init();
    modeButton.init();

    // Flex sensors (required).
    for (uint8_t f = 0; f < NUM_FINGERS; f++) {
        if (!flexSensors.setCalibration(f, FLEX_CALIBRATION[f].straight, FLEX_CALIBRATION[f].bent))
            printf("# WARNING: invalid hard-coded calibration for finger %u\n", f);
    }
    while (!flexSensors.init()) {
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

        // Serial keys (non-blocking: returns immediately if nothing is waiting).
        int key = getchar_timeout_us(0);
        if (key != PICO_ERROR_TIMEOUT)
            app.handleKey(key);
    }
}
