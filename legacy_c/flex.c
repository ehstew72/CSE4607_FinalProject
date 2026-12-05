// flex.c - Convert ADS7830 readings from a flex sensor voltage divider
#include "flex.h"

float flex_volts(const flex_cfg_t *cfg, int raw)
{
    return raw * cfg->vref / 255.0f;
}

float flex_ohms(const flex_cfg_t *cfg, int raw)
{
    if (raw <= 0 || raw >= 255)
        return -1.0f;

    if (cfg->flex_on_top)
        return cfg->r_fixed * (255.0f - raw) / (float)raw;   // Vout = Vin*Rf/(Rflex+Rf)
    else
        return cfg->r_fixed * (float)raw / (255.0f - raw);   // Vout = Vin*Rflex/(Rflex+Rf)
}
