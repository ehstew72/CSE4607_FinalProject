// GloveDisplay.cpp - What the glove's OLED shows (screens for each mode)
#include "GloveDisplay.h"

#include <string.h>
#include "pico/stdlib.h"
#include "config.h"

static uint32_t nowMs() { return to_ms_since_boot(get_absolute_time()); }

GloveDisplay::GloveDisplay(Ssd1306 &oled)
    : oled_(oled), pending_(false), asleep_(false), lastFrameMs_(0), lastActivityMs_(0)
{
    memset(&shown_, 0, sizeof(shown_));
    memset(&wanted_, 0, sizeof(wanted_));
}

bool GloveDisplay::begin()
{
    return oled_.init(DISPLAY_ADDRESS, DISPLAY_ALT_ADDRESS, DISPLAY_ROTATE_180);
}

void GloveDisplay::drawCentered(int y, const char *text, uint8_t scale)
{
    int x = (oled_.width() - Ssd1306::textWidth(text, scale)) / 2;
    oled_.drawText(x < 0 ? 0 : x, y, text, scale);
}

void GloveDisplay::showBoot(const char *line1, const char *line2, const char *line3)
{
    if (!present())
        return;
    oled_.clear();
    drawCentered(2, "ASL GLOVE", 2);
    oled_.drawHLine(0, 20, oled_.width());
    drawCentered(28, line1, 1);
    drawCentered(40, line2, 1);
    drawCentered(52, line3, 1);
    oled_.flushBlocking();
}

void GloveDisplay::update(const DisplayModel &model)
{
    if (!present())
        return;
    if (memcmp(&model, &wanted_, sizeof(model)) == 0)
        return;

    // "Activity" = something the wearer did, not just the match bar or the
    // still/moving flag jittering. Only activity keeps the screen awake.
    bool activity = model.screen != wanted_.screen || model.letter != wanted_.letter ||
                    model.letterState != wanted_.letterState ||
                    strcmp(model.typed, wanted_.typed) != 0 || strcmp(model.big, wanted_.big) != 0 ||
                    strcmp(model.title, wanted_.title) != 0 || model.countdown != wanted_.countdown;

    wanted_  = model;
    pending_ = true;

    if (activity) {
        lastActivityMs_ = nowMs();
        if (asleep_) {
            oled_.setPower(true);
            asleep_ = false;
        }
    }
}

void GloveDisplay::service()
{
    if (!present())
        return;

    // Finish sending the current frame first, one page per call.
    if (oled_.flushing()) {
        oled_.serviceFlush();
        return;
    }

    uint32_t now = nowMs();

    // Turn the panel off after a while with no activity (saves power and
    // avoids OLED burn-in). Any new activity wakes it in update().
    if (!asleep_ && DISPLAY_SLEEP_MS > 0 && now - lastActivityMs_ >= DISPLAY_SLEEP_MS) {
        oled_.setPower(false);
        asleep_ = true;
        return;
    }

    if (pending_ && !asleep_ && now - lastFrameMs_ >= DISPLAY_FRAME_MS) {
        render(wanted_);
        shown_       = wanted_;
        pending_     = false;
        lastFrameMs_ = now;
        oled_.startFlush();
    }
}

// ---- Screens (layout for 128x64) ---------------------------------------------

void GloveDisplay::drawHeader(const DisplayModel &m)
{
    oled_.drawText(0, 0, m.title, 1);
    oled_.drawText(oled_.width() - Ssd1306::textWidth(m.status, 1), 0, m.status, 1);
    oled_.drawHLine(0, 10, oled_.width());
}

void GloveDisplay::render(const DisplayModel &m)
{
    oled_.clear();
    const int W = oled_.width();

    switch (m.screen) {
    case DisplayModel::ASL: {
        drawHeader(m);
        // Big candidate letter (5x7 font x4 = 20x28 pixels).
        oled_.drawChar(2, 14, m.letter ? m.letter : '-', 4);

        static const char *const STATE_TEXT[] = { "NO MATCH", "HOLD...", "TYPED" };
        oled_.drawText(30, 15, STATE_TEXT[m.letterState > 2 ? 0 : m.letterState], 1);

        // Match bar: how close the pose is to the best letter.
        oled_.drawRect(30, 27, W - 32, 9);
        oled_.fillRect(32, 29, (W - 36) * m.matchPercent / 100, 5);

        oled_.drawHLine(0, 46, W);
        oled_.drawText(0, 52, m.typed, 1);
        break;
    }

    case DisplayModel::MOUSE:
        drawHeader(m);
        drawCentered(16, m.big, 2);
        oled_.drawText(0, 38, m.sub, 1);
        oled_.drawText(0, 48, m.sub2, 1);
        break;

    case DisplayModel::CALIBRATING:
    case DisplayModel::RECORDING:
        drawHeader(m);
        oled_.drawText(0, 16, m.big, 2);
        oled_.drawText(0, 36, m.sub, 1);
        if (m.countdown > 0)
            oled_.drawChar(W - 17, 40, (char)('0' + (m.countdown > 9 ? 9 : m.countdown)), 3);
        oled_.drawText(0, 56, m.hint, 1);
        break;

    case DisplayModel::BANNER:
        drawCentered(18, m.big, 2);
        drawCentered(44, m.sub, 1);
        break;
    }
}
