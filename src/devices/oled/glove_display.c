// glove_display.c - What the glove's OLED shows (screens for each mode)
#include "glove_display.h"

#include <string.h>
#include "pico/stdlib.h"
#include "config.h"

static uint32_t now_ms(void) { return to_ms_since_boot(get_absolute_time()); }

void glove_display_setup(glove_display_t *gd, ssd1306_t *oled)
{
    gd->oled = oled;
    memset(&gd->wanted, 0, sizeof(gd->wanted));
    gd->pending          = false;
    gd->asleep           = false;
    gd->last_frame_ms    = 0;
    gd->last_activity_ms = 0;
}

bool glove_display_begin(glove_display_t *gd)
{
    return ssd1306_init(gd->oled, DISPLAY_ADDRESS, DISPLAY_ALT_ADDRESS, DISPLAY_ROTATE_180);
}

bool glove_display_present(const glove_display_t *gd)
{
    return gd->oled->present;
}

static void draw_centered(glove_display_t *gd, int y, const char *text, uint8_t scale)
{
    int x = (gd->oled->width - ssd1306_text_width(text, scale)) / 2;
    ssd1306_draw_text(gd->oled, x < 0 ? 0 : x, y, text, scale);
}

void glove_display_show_boot(glove_display_t *gd, const char *line1, const char *line2, const char *line3)
{
    if (!glove_display_present(gd))
        return;
    ssd1306_clear(gd->oled);
    draw_centered(gd, 2, "ASL GLOVE", 2);
    ssd1306_draw_hline(gd->oled, 0, 20, gd->oled->width);
    draw_centered(gd, 28, line1, 1);
    draw_centered(gd, 40, line2, 1);
    draw_centered(gd, 52, line3, 1);
    ssd1306_flush_blocking(gd->oled);
}

void glove_display_update(glove_display_t *gd, const display_model_t *model)
{
    if (!glove_display_present(gd))
        return;
    if (memcmp(model, &gd->wanted, sizeof(*model)) == 0)
        return;

    // "Activity" = something the wearer did, not just the match bar or the
    // still/moving flag jittering. Only activity keeps the screen awake.
    const display_model_t *old = &gd->wanted;
    bool activity = model->screen != old->screen || model->letter != old->letter ||
                    model->letter_state != old->letter_state ||
                    strcmp(model->typed, old->typed) != 0 || strcmp(model->big, old->big) != 0 ||
                    strcmp(model->title, old->title) != 0 || model->countdown != old->countdown;

    gd->wanted  = *model;
    gd->pending = true;

    if (activity) {
        gd->last_activity_ms = now_ms();
        if (gd->asleep) {
            ssd1306_set_power(gd->oled, true);
            gd->asleep = false;
        }
    }
}

// ---- Screens (layout for 128x64) ---------------------------------------------

static void draw_header(glove_display_t *gd, const display_model_t *m)
{
    ssd1306_draw_text(gd->oled, 0, 0, m->title, 1);
    ssd1306_draw_text(gd->oled, gd->oled->width - ssd1306_text_width(m->status, 1), 0, m->status, 1);
    ssd1306_draw_hline(gd->oled, 0, 10, gd->oled->width);
}

static void render(glove_display_t *gd, const display_model_t *m)
{
    ssd1306_t *d = gd->oled;
    const int  W = d->width;
    ssd1306_clear(d);

    switch (m->screen) {
    case SCREEN_ASL: {
        draw_header(gd, m);
        // Big candidate letter (5x7 font x4 = 20x28 pixels).
        ssd1306_draw_char(d, 2, 14, m->letter ? m->letter : '-', 4);

        static const char *const STATE_TEXT[] = { "NO MATCH", "HOLD...", "TYPED" };
        ssd1306_draw_text(d, 30, 15, STATE_TEXT[m->letter_state > 2 ? 0 : m->letter_state], 1);

        // Match bar: the best letter's share of the forest votes.
        ssd1306_draw_rect(d, 30, 27, W - 32, 9);
        ssd1306_fill_rect(d, 32, 29, (W - 36) * m->match_percent / 100, 5, true);

        ssd1306_draw_hline(d, 0, 46, W);
        ssd1306_draw_text(d, 0, 52, m->typed, 1);
        break;
    }

    case SCREEN_MOUSE:
        draw_header(gd, m);
        draw_centered(gd, 16, m->big, 2);
        ssd1306_draw_text(d, 0, 38, m->sub, 1);
        ssd1306_draw_text(d, 0, 48, m->sub2, 1);
        break;

    case SCREEN_CALIBRATING:
        draw_header(gd, m);
        ssd1306_draw_text(d, 0, 16, m->big, 2);
        ssd1306_draw_text(d, 0, 36, m->sub, 1);
        if (m->countdown > 0)
            ssd1306_draw_char(d, W - 17, 40, (char)('0' + (m->countdown > 9 ? 9 : m->countdown)), 3);
        ssd1306_draw_text(d, 0, 56, m->hint, 1);
        break;

    case SCREEN_BANNER:
        draw_centered(gd, 18, m->big, 2);
        draw_centered(gd, 44, m->sub, 1);
        break;

    default:
        break;
    }
}

void glove_display_service(glove_display_t *gd)
{
    if (!glove_display_present(gd))
        return;

    // Finish sending the current frame first, one page per call.
    if (ssd1306_flushing(gd->oled)) {
        ssd1306_service_flush(gd->oled);
        return;
    }

    uint32_t now = now_ms();

    // Unless DISPLAY_ALWAYS_ON, turn the panel off after a while with no
    // activity (saves power and avoids OLED burn-in). Any new activity wakes
    // it in glove_display_update().
    if (!DISPLAY_ALWAYS_ON && !gd->asleep && now - gd->last_activity_ms >= DISPLAY_SLEEP_MS) {
        ssd1306_set_power(gd->oled, false);
        gd->asleep = true;
        return;
    }

    if (gd->pending && !gd->asleep && now - gd->last_frame_ms >= DISPLAY_FRAME_MS) {
        render(gd, &gd->wanted);
        gd->pending       = false;
        gd->last_frame_ms = now;
        ssd1306_start_flush(gd->oled);
    }
}
