// GloveDisplay.h - What the glove's OLED shows (screens for each mode)
//
// The app fills a DisplayModel every tick ("what should be on screen") and
// passes it to update(). The screen is redrawn only when the model changes,
// at most once per DISPLAY_FRAME_MS, and sent one page per service() call,
// so drawing never holds up the 100 Hz sensor loop.
//
// Screens (128x64 layout):
//   ASL          mode + IMU status / big candidate letter / match bar / typed text
//   MOUSE        mode / palm and finger direction
//   CALIBRATING  step ("EXTEND", "MAKE FIST", "HOLD") / countdown / hint
//   RECORDING    same layout as calibration
//   BANNER       short result for ~1.5 s ("CAL DONE", "SAVED L", ...)
#pragma once

#include <stdint.h>
#include "Ssd1306.h"

struct DisplayModel {
    enum Screen : uint8_t { ASL, MOUSE, CALIBRATING, RECORDING, BANNER };

    Screen  screen;
    char    title[22];     // top line, left (mode name)
    char    status[8];     // top line, right ("IMU", "MOVE", "NO IMU", "1/2")
    char    big[11];       // large text (calibration step, banner)
    char    sub[22];       // one line under the large text
    char    sub2[22];      // second line (mouse mode)
    char    hint[22];      // bottom line hint
    uint8_t countdown;     // seconds left, 0 = none
    // ASL screen
    char    letter;        // candidate letter, 0 = none
    uint8_t letterState;   // 0 = no match, 1 = holding, 2 = typed
    uint8_t matchPercent;  // 0-100, how close the best template is
    char    typed[22];     // tail of the typed text
};

class GloveDisplay {
public:
    explicit GloveDisplay(Ssd1306 &oled);

    // Finds the display and clears it. Returns false if it is not connected
    // (everything else keeps working; display calls then do nothing).
    bool begin();
    bool present() const { return oled_.present(); }

    // Start-up screen, drawn and sent immediately (blocking; start-up only).
    void showBoot(const char *line1, const char *line2, const char *line3);

    // Call every tick with what should be on screen.
    void update(const DisplayModel &model);

    // Call on every main-loop pass: draws pending changes and sends one page.
    void service();

private:
    void render(const DisplayModel &m);
    void drawHeader(const DisplayModel &m);
    void drawCentered(int y, const char *text, uint8_t scale);

    Ssd1306      &oled_;
    DisplayModel  shown_;        // last model drawn
    DisplayModel  wanted_;       // newest model from the app
    bool          pending_;      // wanted_ differs from what is on screen
    bool          asleep_;
    uint32_t      lastFrameMs_;
    uint32_t      lastActivityMs_;
};
