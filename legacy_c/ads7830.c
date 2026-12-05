// ads7830.c - Minimal driver for the ADS7830 8-channel, 8-bit I2C ADC
#include "ads7830.h"
#include "pico/stdlib.h"

#define I2C_TIMEOUT_US  10000

// Command byte: [SD | C2 C1 C0 | PD1 PD0 | x x]
#define CMD_SINGLE_ENDED  0x80
#define CMD_PD_REF_ON     0x0C   // internal ref on + ADC on (Adafruit library default)

// The chip's channel-select bits are interleaved:
// CH0=000, CH1=100, CH2=001, CH3=101, CH4=010, CH5=110, CH6=011, CH7=111
static uint8_t make_cmd(uint8_t ch)
{
    uint8_t sel = ((ch >> 1) | ((ch & 1) << 2)) & 0x07;
    return CMD_SINGLE_ENDED | (sel << 4) | CMD_PD_REF_ON;
}

static void setup_pins(ads7830_t *dev)
{
    i2c_init(dev->i2c, dev->baud);
    gpio_set_function(dev->sda, GPIO_FUNC_I2C);
    gpio_set_function(dev->scl, GPIO_FUNC_I2C);
    gpio_pull_up(dev->sda);
    gpio_pull_up(dev->scl);
}

// Free a stuck bus (device holding SDA low), send STOP, re-init the peripheral.
static void bus_recover(ads7830_t *dev)
{
    gpio_set_function(dev->sda, GPIO_FUNC_SIO);
    gpio_set_function(dev->scl, GPIO_FUNC_SIO);
    gpio_set_dir(dev->sda, GPIO_IN);
    gpio_set_dir(dev->scl, GPIO_OUT);

    for (int i = 0; i < 9 && !gpio_get(dev->sda); i++) {
        gpio_put(dev->scl, 0); sleep_us(5);
        gpio_put(dev->scl, 1); sleep_us(5);
    }
    gpio_set_dir(dev->sda, GPIO_OUT);
    gpio_put(dev->sda, 0); sleep_us(5);
    gpio_put(dev->scl, 1); sleep_us(5);
    gpio_put(dev->sda, 1); sleep_us(5);

    i2c_deinit(dev->i2c);
    setup_pins(dev);
}

bool ads7830_init(ads7830_t *dev, i2c_inst_t *i2c, uint sda, uint scl,
                  uint baud, uint8_t addr)
{
    dev->i2c  = i2c;
    dev->addr = addr;
    dev->sda  = sda;
    dev->scl  = scl;
    dev->baud = baud;
    setup_pins(dev);
    return ads7830_present(dev);
}

bool ads7830_present(ads7830_t *dev)
{
    uint8_t dummy;
    return i2c_read_timeout_us(dev->i2c, dev->addr, &dummy, 1, false, I2C_TIMEOUT_US) >= 0;
}

// One attempt: write command, repeated start, read 1 byte.
static int read_once(ads7830_t *dev, uint8_t cmd)
{
    uint8_t value;
    int ret = i2c_write_timeout_us(dev->i2c, dev->addr, &cmd, 1, true, I2C_TIMEOUT_US);
    if (ret != 1)
        return ret < 0 ? ret : PICO_ERROR_GENERIC;
    ret = i2c_read_timeout_us(dev->i2c, dev->addr, &value, 1, false, I2C_TIMEOUT_US);
    if (ret != 1)
        return ret < 0 ? ret : PICO_ERROR_GENERIC;
    return value;
}

int ads7830_read(ads7830_t *dev, uint8_t channel)
{
    if (channel >= ADS7830_NUM_CHANNELS)
        return PICO_ERROR_INVALID_ARG;

    uint8_t cmd = make_cmd(channel);
    int v = read_once(dev, cmd);
    if (v < 0) {            // one retry after freeing the bus
        bus_recover(dev);
        v = read_once(dev, cmd);
    }
    return v;
}

int ads7830_read_range(ads7830_t *dev, uint8_t first, uint8_t count, int *out)
{
    int ok = 0;
    for (uint8_t i = 0; i < count; i++) {
        int v = ads7830_read(dev, first + i);
        out[i] = (v < 0) ? -1 : v;
        if (v >= 0)
            ok++;
    }
    return ok;
}
