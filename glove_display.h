// glove_display.h - What the glove's OLED shows (screens for each mode)
//
// The app fills a display_model_t every tick ("what should be on screen") and
// passes it to glove_display_update(). The screen is redrawn only when the
// model changes, at most once per DISPLAY_FRAME_MS, and sent one page per
// glove_display_service() call, so drawing never holds up the 100 Hz sensor loop.
//
// Screens (128x64 layout):
//   ASL          mode + IMU status / big candidate letter / match bar / typed text
//   MOUSE        mode / palm and finger direction
//   CALIBRATING  step ("EXTEND", "MAKE FIST", "HOLD") / countdown / hint
//   RECORDING    same layout as calibration
//   BANNER       short result for ~1.5 s ("CAL DONE", "SAVED L", ...)
#ifndef GLOVE_DISPLAY_H
#define GLOVE_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>
#include "ssd1306.h"

typedef enum {
    SCREEN_ASL,
    SCREEN_MOUSE,
    SCREEN_CALIBRATING,
    SCREEN_RECORDING,
    SCREEN_BANNER
} screen_t;

typedef struct {
    uint8_t screen;          // screen_t
    char    title[22];       // top line, left (mode name)
    char    status[8];       // top line, right ("IMU", "MOVE", "NO IMU", "1/2")
    char    big[11];         // large text (calibration step, banner)
    char    sub[22];         // one line under the large text
    char    sub2[22];        // second line (mouse mode)
    char    hint[22];        // bottom line hint
    uint8_t countdown;       // seconds left, 0 = none
    // ASL screen
    char    letter;          // candidate letter, 0 = none
    uint8_t letter_state;    // 0 = no match, 1 = holding, 2 = typed
    uint8_t match_percent;   // 0-100, how close the best template is
    char    typed[22];       // tail of the typed text
} display_model_t;

typedef struct {
    ssd1306_t       *oled;
    display_model_t  wanted;            // newest model from the app
    bool             pending;           // wanted differs from what is on screen
    bool             asleep;
    uint32_t         last_frame_ms;
    uint32_t         last_activity_ms;
} glove_display_t;

void glove_display_setup(glove_display_t *gd, ssd1306_t *oled);

// Finds the display and clears it. Returns false if it is not connected
// (everything else keeps working; display calls then do nothing).
bool glove_display_begin(glove_display_t *gd);
bool glove_display_present(const glove_display_t *gd);

// Start-up screen, drawn and sent immediately (blocking; start-up only).
void glove_display_show_boot(glove_display_t *gd, const char *line1, const char *line2, const char *line3);

// Call every tick with what should be on screen.
void glove_display_update(glove_display_t *gd, const display_model_t *model);

// Call on every main-loop pass: draws pending changes and sends one page.
void glove_display_service(glove_display_t *gd);

#endif
