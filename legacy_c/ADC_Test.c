// ADC_Test.c - Flex sensor test for the ASL glove (ADS7830 on I2C0, GP16/GP17)
#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "ads7830.h"
#include "flex.h"

// ---- Hardware config -------------------------------------------------------
#define I2C_PORT      i2c0
#define I2C_SDA       16          // Pico pin 21
#define I2C_SCL       17          // Pico pin 22
#define I2C_BAUD      (100 * 1000)

#define FIRST_CH      0           // A0
#define NUM_CH        5           // A0 - A4 (one per finger)

#define SAMPLE_MS     200

static const flex_cfg_t FLEX_CFG = {
    .vref        = 3.3f,
    .r_fixed     = 10000.0f,      // set to your actual fixed resistor
    .flex_on_top = true,          // see flex.h for the two wiring options
};

static const char *FINGER[NUM_CH] = { "Thumb", "Index", "Middle", "Ring", "Pinky" };

// ---------------------------------------------------------------------------

int main(void)
{
    stdio_init_all();

    if (cyw43_arch_init()) {
        printf("CYW43 init failed\n");
        return -1;
    }
    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1);   // LED on = running
    cyw43_arch_gpio_put(CYW43_WL_GPIO_SMPS_PIN, 1);  // low-ripple 3V3 regulator mode

    sleep_ms(2000);   // let USB serial connect

    ads7830_t adc;
    if (ads7830_init(&adc, I2C_PORT, I2C_SDA, I2C_SCL, I2C_BAUD, ADS7830_DEFAULT_ADDR))
        printf("ADS7830 found at 0x%02X\n", adc.addr);
    else
        printf("ADS7830 NOT found at 0x%02X - check wiring/power\n", adc.addr);

    int raw[NUM_CH];
    bool led = true;

    while (true) {
        ads7830_read_range(&adc, FIRST_CH, NUM_CH, raw);

        for (int i = 0; i < NUM_CH; i++) {
            if (raw[i] < 0)
                printf("%s: ERR  ", FINGER[i]);
            else
                printf("%s: %3d (%5.0f ohm)  ", FINGER[i], raw[i], flex_ohms(&FLEX_CFG, raw[i]));
        }
        printf("\n");

        led = !led;
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, led);   // heartbeat
        sleep_ms(SAMPLE_MS);
    }
}
