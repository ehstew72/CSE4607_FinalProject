# ASL Glove Firmware: Code Structure Guide

> Copy of the team's Code Structure Guide doc, kept in the repo. Keep both in sync when the design changes.
>
> The firmware is written in plain C. An earlier C++ version (same behaviour, CamelCase class names) is kept on the `cpp-version` branch and the `cpp-final` tag.

## Overview

The glove firmware runs on a Raspberry Pi Pico 2 W and works today as an **ASL keyboard over Bluetooth**: it reads five flex sensors and a BNO085 IMU, recognizes 21 letters (A, B, C, D, E, F, G, H, I, K, L, O, P, Q, R, S, T, V, W, X and Y), and types each recognized letter on the paired computer as a Bluetooth LE keyboard. Quick wrist flicks with an open hand type space, period, Enter and Backspace. In mouse mode the glove is a Bluetooth **air mouse**: point to move the cursor, bend fingers to click, bend the thumb and tilt to scroll. It also shows the letters over USB serial and on a small OLED screen.

| Feature | Status |
| --- | --- |
| ASL keyboard mode (letter recognition, typed over Bluetooth + serial) | Working |
| Calibration (button or serial key), returns to the mode it came from | Working |
| Mode switching between ASL and mouse | Working |
| Letter templates recorded from the glove at runtime | Working |
| Flick keys: space, period, Enter, Backspace (wrist flick with an open hand) | Working |
| OLED display: mode, calibration steps, candidate letter, typed text | Working |
| IMU orientation in letter recognition | On: every template includes gravity (weight 8 = ×2) |
| Mouse mode (air mouse: point to move, index = left button, middle = right, pinky = clutch, thumb + tilt = scroll, `+` / `-` = speed) | Working |
| Bluetooth LE keyboard + mouse ("ASL Glove") | Working |

The IMU is **required**. At start-up the glove waits until it answers, like the ADC. If it stops sending for 0.5 s while running, the glove pauses (no letters, no Bluetooth input) until it is reset; there is no automatic reconnect. The OLED is optional: without it the glove runs on serial output alone. Every value you are likely to tune is in `config.h`.

The formulas used at each step (normalization, filter, distance, thresholds) are explained with worked examples in [MATH.md](MATH.md).

## The big picture

The code is stacked in layers, and each layer only calls the one below it.

![Code layers: main down to hardware](images/code-layers.png)

`main.c` starts everything (Bluetooth first, so it can pair while start-up waits for a sensor) and hands each 10 ms tick to the state machine. Bluetooth runs by itself in a background interrupt. Only the drivers talk to the chips, so the classifier has no hardware code and can be tested on a laptop. A new device means a new driver and sensor module; the layers above it barely change.

## File-by-file guide

Each file has one job, and files are grouped by device: `src/devices/flex`, `imu`, `oled`, `ble` and `board`, plus `src/app` and `src/recognition`. Every folder is on the include path, so files include each other by name only. Most day-to-day changes happen in `src/config.h`; the other files change only when you add a feature.

| File | Layer | What it does | Edit it when you want to… |
| --- | --- | --- | --- |
| `src/config.h` | Settings | Pins, timing, display settings, flex calibration, letter templates, recognition thresholds, flick keys | Paste in a calibration or letter, move a pin, tune recognition or the display |
| `src/main.c` | Start-up | Sets up USB, the LED chip, Bluetooth, the I2C bus (with a device scan), buttons, sensors and the OLED, then runs the main loop | Add a new device to start-up |
| `src/app/app_state_machine.h/.c` | App | The modes: ASL keyboard, mouse, calibration, recording, plus the IMU-lost pause. Sends letters and test mouse input over Bluetooth. Serial keys, printed output, and what the OLED should show | Change what a mode does, add a mode or a key |
| `src/devices/ble/`: `ble_hid.h/.c`, `glove_gatt.gatt`, `btstack_config.h` | Output | Bluetooth LE keyboard + mouse (HID over GATT): `ble_hid_type()`, `ble_hid_mouse_move()`, `ble_hid_mouse_click()`, `ble_hid_mouse_hold()` (buttons held down, for drag), `ble_hid_mouse_scroll()` (wheel). Built from BTstack's HOG demos (from Alex's repo) | Rarely; to send new keys or change the BLE name |
| `src/devices/oled/glove_display.h/.c` | App | The OLED screens for each mode, calibration steps and result banners; redraws only when something changes | Change what the screen shows |
| `src/recognition/gesture_classifier.h/.c` | Recognition | Distance to every template, closest letter, thresholds, stability check | Change how letters are matched |
| `src/recognition/flick_detector.h/.c` | Recognition | Finds quick wrist flicks in the fingertip swing speed and says which way (back of hand, palm, thumb, pinky side) | Change how a flick is detected |
| `src/devices/flex/flex_sensors.h/.c` | Sensors | Reads 5 fingers, normalizes to 0–255 with the calibration, low-pass filters | Change filtering or normalization |
| `src/devices/imu/`: `imu.h/.c`, `imu_config.h` | Sensors | Reads the IMU: orientation, gravity, gyro, hand pose, "still" flag, fingertip swing speed in the hand's frame (for flicks), pointer turn speed in the room frame (for the air mouse), and `imu_alive()` (IMU still sending?) (from Alex's repo) | Turn IMU reports on or off, tune stillness or the lost-IMU timeout |
| `src/devices/flex/ads7830.h/.c` | Driver | Talks to the ADC chip over I2C, one channel at a time | Rarely; only for ADC changes |
| `src/devices/imu/`: `bno08x.h/.c`, `sh2/` | Driver | Talks to the BNO085 over I2C using CEVA's SH-2 library (unmodified, plain C) | Rarely |
| `src/devices/oled/`: `ssd1306.h/.c`, `font5x7.h` | Driver | Talks to the OLED over I2C, one 128-byte page per loop pass; 5×7 pixel font | Rarely; only for a different display |
| `src/devices/board/button.h/.c` | Hardware helper | Debounced push button: one event per press | Change debounce behaviour |
| `src/devices/board/status_led.h/.c` | Hardware helper | LED blink patterns that never pause the program | Change LED patterns |
| `CMakeLists.txt` | Build | Lists every source file and library | Add a new `.c` file |

## What happens every 10 ms

In ASL mode, every 10 ms tick runs the same loop as the hand-drawn ASL mode diagram; the wireless step is `ble_hid_type()` when a letter is typed.

![ASL mode pipeline: one pass every 10 ms](images/asl-pipeline.png)

- **Thresholds:** the closest distance must be at most 44000 (5 fingers + 3 gravity values at ×2), and the runner-up letter at least 2× farther away.
- **Stable + still:** the same letter must win 30 ticks in a row (0.3 s) while the IMU reports the hand is still.
- **Typed once:** holding a letter types it once (one Bluetooth key press, lowercase); relax or change letters to type again.
- **Flick keys:** in the same tick, before the letter check, the flick detector looks at the fingertip swing speed. A flick that counts types its key at once (see [Flick keys](#flick-keys)). Letters need a still hand and flicks need a fast one, so the two don't get in each other's way.

The IMU is read continuously in between ticks, so its newest values are always ready when the tick needs them.

## The state machine

The glove is always in exactly one state. The MODE button switches between ASL keyboard and mouse; the CAL button starts calibration from either mode and returns to that mode afterwards.

![App state machine: 2 modes, calibration, recording](images/state-machine.png)

No state ever pauses the program: each 10 ms tick moves the current state one small step forward, so the IMU, LED, OLED and serial keys keep working during a calibration countdown. The states are an `enum` (`app_state_t`) in `app_state_machine.h`, and each has its own `tick_...` function in `app_state_machine.c`. Every module is a `struct` plus functions that take a pointer to it, for example `flex_update(&flex)`. The MODE button is ignored while calibrating; RECORDING is a development tool for adding letters and is only reachable from ASL mode.

Before any state runs, `app_tick()` checks `imu_alive()`. If the IMU has been silent for `IMU_TIMEOUT_MS` (500 ms, `imu_config.h`), the app enters a PAUSED condition that overrides every state: nothing runs or is sent, serial keys other than `h` are ignored, and it stays paused until reset.

## Using it: keys, output and LED

Open a serial monitor on the Pico's USB port. Lines starting with `#` are messages; every other line is a reading. Every button has a serial key that does the same thing, so you can test without buttons.

| Key | Action | Works in |
| --- | --- | --- |
| `c` | Start calibration; press again to cancel | Any mode |
| `m` | Switch ASL keyboard ↔ mouse (same as the MODE button) | ASL, mouse |
| `r` then a letter | Record a template for that letter | ASL |
| `t` | Print all letter templates, ready to paste into `config.h` | Any |
| `p` | Print the flex calibration, ready to paste into `config.h` | Any |
| `x` | Clear the typed text | Any |
| `s` | Pause or resume the reading stream (`# KEY:` lines still print) | Any |
| `o` | Switch readable text ↔ CSV | Any |
| `z` | Zero the IMU heading (palm/finger direction) | Any |
| `i` `j` `k` `l` | Bluetooth mouse test: move up / left / down / right (`MOUSE_TEST_STEP` counts) | Mouse |
| `[` / `]` | Bluetooth mouse test: left / right click | Mouse |
| `+` / `-` (also `=` / `_`) | Cursor speed ×1.25 / ÷1.25 (2–60 counts per degree, until reset) | Mouse |
| `h` or `?` | Print the help | Any (also while paused) |

After `r`, the next letter typed is the letter being recorded, so `r` then `c` records the letter C.

### Reading the ASL output line

```
T 105/  0/  0 I 98/  0/  0 ... | L    475  V  93850 -> L [L] | g 130 128 250 still
# KEY: L    text: LVW
# FLICK pinky peak back   +40 thumb  -420 deg/s, 9 ticks -> accepted
# KEY: SPACE    text: LVW 
```

- **T, I, M, R, P** — thumb, index, middle, ring, pinky as raw / normalized / filtered (normalized and filtered: 0 = straight, 255 = bent).
- **L 475** — closest letter and its distance (0 = perfect match).
- **V 93850** — the closest different letter, used to catch ambiguous poses.
- **-> L** — this sample passed both checks; `-` means rejected.
- **[L]** — the stable letter: held 0.3 s while still. This is what gets typed.
- **g 130 128 250** — gravity direction from the IMU (128 = 0 g); **still / MOVING** — whether the hand is still enough to confirm a letter; **OPEN** — the hand counts as open, so a flick would type a key.
- **# FLICK** — one fast wrist movement: its direction, peak fingertip speeds (deg/s), length in ticks, and whether it counted (`accepted`, `hand not open` with each finger's bend vs. its limit, `no clear direction`, `too long`).
- **# KEY: L** — a letter (or SPACE / PERIOD / ENTER / BACKSPACE) was typed; **text:** is everything typed so far; **(BLE: sent)** or why it was not sent (e.g. Bluetooth not connected).

Other `#` lines: `# BLE: ...` whenever the Bluetooth state changes, `# BLE mouse: ...` after a mouse test key, and `# IMU stopped responding - glove PAUSED ...` every 5 s while paused.

A distance is a squared error, so it grows fast: one finger fully wrong adds 65,025. The average error per finger is the square root of (distance ÷ 5).

### Flick keys

In ASL keyboard mode, a quick flick of the wrist with the hand **open** types one key. Directions are relative to the hand, named as if the palm faces down:

| Flick the fingertips toward… | Key | Typed text line |
| --- | --- | --- |
| Back of the hand (up) | Period `.` | adds `.` |
| Palm side (down) | Enter | cleared (line sent) |
| Thumb side | Backspace | last character removed |
| Pinky side | Space | adds a space |

- **Open hand:** every finger's filtered bend must be at or under its `FLICK_OPEN_MAX` limit when the flick starts. The limits are loose (thumb 140, ring 150, others 110 out of 255) so a finger that isn't perfectly straight still counts. None of the letter templates pass this check.
- **Speed, not position:** the gyro's rotation is turned into how fast the fingertips swing (`ω × finger axis`) and split into back/palm and thumb/pinky parts (`tip_back_dps`, `tip_thumb_dps` in `imu.c`). Twisting the forearm adds nothing, and moving the whole arm without rotating the wrist barely registers.
- **One flick:** starts above 300 deg/s, ends when the swing slows under 120 deg/s (the turning point), and must be over within 0.3 s. The fastest moment decides the direction, which must be 1.5× stronger than the other axis. Then 0.4 s is ignored so the swing back doesn't type the opposite key.

### Air mouse

Press MODE (or `m`) and point the hand at the screen like a laser pointer.

| Action | What to do |
| --- | --- |
| Move the cursor | Turn the hand left/right and tilt it up/down |
| Left button | Bend the index finger; straighten to release. Hold it bent to drag; two quick bends = double click (the computer decides) |
| Right button | Bend the middle finger |
| Clutch (cursor stays put) | Bend the pinky, move the hand back to a comfortable spot, straighten |
| Scroll | Bend the thumb (cursor stays put), tilt the hand up to scroll up, down to scroll down; straighten to stop |
| Change speed | Serial keys `+` / `-` |

- **Speed, not position:** the gyro's turning speed is rotated into the room frame with the Game Rotation Vector (`point_right_dps`, `point_up_dps` in `imu.c`). Rolling the wrist does not move the cursor. There is no fixed center, which is why there is a clutch.
- **Counts:** below 4 deg/s nothing moves (hides tremor); faster turns move further (×2 at 120 deg/s); 12 counts per degree at start-up (`+` / `-` change it live; put the value you like in `MOUSE_COUNTS_PER_DEG`); leftover fractions carry to the next tick.
- **Scroll:** the thumb turns scrolling on above a bend of 150 and off below 90. While on, the up/down tilt speed becomes wheel steps (0.15 steps per degree, below 8 deg/s nothing). The mouse report has a wheel byte, so after flashing this version for the first time remove "ASL Glove" from the computer's Bluetooth list and pair again. Starting or stopping a scroll drops the waiting movement like a click does.
- **Buttons:** a finger presses above a bend of 150 and releases below 90, so it can't chatter. The button stays down in every report while held (`ble_hid_mouse_hold()`), so drag works. Leaving mouse mode releases all buttons.
- **Steady clicks:** movement is sent 80 ms late; a press or release throws away the movement still waiting (the nudge from bending the finger) and freezes the cursor for 150 ms.
- **Serial:** `MOUSE point right +12.3 up -4.1 deg/s  L- ...` (L / R = buttons down, CLUTCH, SCROLL, FREEZE, then the current speed) and a `# MOUSE buttons:` / `# MOUSE scroll` line on every change. The test keys `i` `j` `k` `l` and `[` `]` still work.

### LED patterns

| LED | Meaning |
| --- | --- |
| Slow even blink (0.5 s on, 0.5 s off) | ASL keyboard mode |
| Short blip once a second | Mouse mode |
| Fast blink | Get into position (countdown) |
| Solid on | Capturing: keep holding |
| Solid for 1 s, then back to the mode pattern | Calibration or recording done |
| Rapid flicker for 1 s | Error or cancelled; previous values kept |
| Rapid flicker that never stops | IMU lost: glove paused, reset to recover |

### OLED screens

| Screen | What it shows |
| --- | --- |
| Start-up | ADC and IMU status; "ADC NOT FOUND" / "IMU NOT FOUND" while one is missing |
| ASL KEYBOARD | Top right: `BT` (Bluetooth ready) or `--`, then IMU (still) or MOVE; the candidate letter, large; NO MATCH, HOLD... or TYPED; a match bar (fuller = closer to the letter); the last 20 typed letters |
| MOUSE | Left / right button state; CLUTCH (paused), SCROLL: tilt, or "point to move" |
| CALIBRATE | Step 1/2 or 2/2; EXTEND, MAKE FIST or HOLD; countdown; "CAL btn = cancel" |
| RECORD LETTER | TYPE KEY, FORM X or HOLD X; countdown |
| Result banner (1.5 s) | CAL DONE, CAL FAILED, CANCELLED, SAVED L, TIMED OUT, ADC ERROR |
| PAUSED | IMU lost; stays until reset |

The screen turns off after 60 s with no activity and wakes on the next letter, mode change or calibration. At boot the serial output also lists every I2C address found (expected: 0x48 ADC, 0x4A IMU; the OLED is checked separately at 0x3D or 0x3C).

## Common tasks

None of these need code changes beyond pasting values into `config.h`. Values set at runtime are lost on reset until they are pasted in and the code is reflashed.

### Calibrate the flex sensors

1. Press the CAL button or type `c`.
2. Hold all five fingers fully straight through the 3 s countdown and the capture.
3. Make a full fist through the second countdown and capture.
4. Solid LED for 1 s (or "CAL DONE" on the OLED) = saved for this session. Flicker / "CAL FAILED" = a finger moved less than 10 counts; the old calibration is kept.
5. Type `p` and paste the printed lines into `FLEX_CALIBRATION` in `config.h` so they load on every boot.

### Add or re-record a letter

1. In ASL mode, type `r`, then the letter (for example `B`).
2. Form the letter and hold it through the countdown and the capture.
3. The letter works immediately. To keep it, paste the printed `{ 'B', { … } },` line into `GESTURE_TEMPLATES` in `config.h` (or type `t` to print the whole table).

The table holds up to 32 templates, and a letter may have several (variants). With flex sensors alone, letters that differ only by orientation or motion get confused.

### Hand orientation (already on)

Orientation is on: every template includes gravity, `GESTURE_GRAVITY_WEIGHT = 8` (each gravity value counts like two fingers, so V and H separate) and `GESTURE_MAX_DISTANCE = 44000`. When adding a letter, record it with the IMU attached and hold it at the angle you will sign it; the last three numbers in its template must not all be 128.

### Tune recognition

| Setting in `config.h` | Default | Raise it if… | Lower it if… |
| --- | --- | --- | --- |
| `GESTURE_MAX_DISTANCE` | 44000 | Good letters show `-> -` with a first distance just over the limit | Relaxed or random hand poses get typed |
| `GESTURE_MARGIN_PERCENT` | 200 | Similar letters get mixed up | Clear letters are rejected as ambiguous |
| `GESTURE_STABLE_TICKS` | 30 (0.3 s) | Letters type while passing through | Typing feels slow |
| `GESTURE_GRAVITY_WEIGHT` | 8 (on, ×2) | Orientation letters get confused | Small wrist angles cause rejections |
| `GESTURE_REQUIRE_STILL` | true | — | Set false to ignore the IMU stillness check |

| `FLICK_MIN_DPS` | 300 deg/s | Flicks trigger by accident | Flicks are missed |
| `FLICK_DOMINANCE_PERCENT` | 150 | Flicks go the wrong way | Many `no clear direction` |
| `FLICK_COOLDOWN_TICKS` | 40 (0.4 s) | One flick types two keys | Fast repeated flicks are missed |
| `FLICK_OPEN_MAX` (per finger) | 140 110 110 150 110 | Many `hand not open` (raise that finger) | Flicks fire from non-open hands |
| `FLICK_KEYS_ENABLED` | true | — | Set false to turn flick keys off |

| `MOUSE_COUNTS_PER_DEG` | 12 | Cursor too slow | Cursor too fast (or try `+` / `-` live first) |
| `MOUSE_DEADZONE_DPS` | 4 deg/s | Cursor creeps while the hand is still | Slow aiming feels sticky |
| `MOUSE_ACCEL_DPS` | 120 (0 = off) | Long moves need too much arm | Fast moves overshoot |
| `MOUSE_PRESS_BEND` / `MOUSE_RELEASE_BEND` | 150 / 90 | Clicks fire by accident | Clicks are missed or double clicks are slow |
| `MOUSE_DELAY_TICKS` / `MOUSE_CLICK_FREEZE_TICKS` | 8 / 15 (80 / 150 ms) | Clicks land off target | Cursor feels laggy or sticks after a click |
| `MOUSE_INVERT_Y` | false | — | Set true if tilting up should move the cursor down |
| `MOUSE_LEFT_FINGER` / `MOUSE_RIGHT_FINGER` / `MOUSE_CLUTCH_FINGER` / `MOUSE_SCROLL_FINGER` | INDEX / MIDDLE / PINKY / THUMB | — | Move a function to another finger |
| `MOUSE_SCROLL_PRESS_BEND` / `MOUSE_SCROLL_RELEASE_BEND` | 150 / 90 | Scrolling turns on by accident (relaxed thumb reads high) | Scrolling is hard to start |
| `MOUSE_SCROLL_STEPS_PER_DEG` | 0.15 | Scrolling too slow | Scrolling too fast |
| `MOUSE_SCROLL_DEADZONE_DPS` | 8 deg/s | Page creeps while scrolling | Small tilts don't scroll |
| `MOUSE_SCROLL_INVERT` | false | — | Set true if scrolling goes the wrong way |
| `MOUSE_GAIN_STEP` / `_MIN` / `_MAX` | 1.25 / 2 / 60 | — | Change how much `+` / `-` change the speed |

The most reliable way to set the threshold: switch to CSV (`o`), sign each letter several times and also relax or move between letters, then plot `best_dist` and put the threshold in the gap between the two groups.

## Wiring reference

Everything runs at 3.3 V; nothing connects to VBUS or 5 V. The ADC, IMU and OLED share one I2C bus, so SDA goes to SDA and SCL to SCL on every board. All pins are set in `config.h`.

![Glove schematic: Pico 2 W, the I2C bus to the ADC, IMU and OLED, the five flex-sensor dividers and the two buttons](images/schematic.png)

In the schematic, the small numbers on the Pico's wires are its physical header pins. Every +3V3 symbol is the Pico's 3V3(OUT) and every ground symbol is GND. The `IMU_RST` labels are one wire, from GP5 to the IMU's RST. The ADC's AD0 and AD1 are tied to GND, which sets its address to 0x48.

Physically, the ADC is wired to the Pico with a STEMMA QT to jumper cable (GND pin 38, 3V3 pin 36, SDA pin 21, SCL pin 22). The other boards chain off the ADC's second STEMMA QT port: ADC → IMU → OLED. Only the IMU's RST needs its own wire.

| Part | Signal | Pico 2 W pin | Required? |
| --- | --- | --- | --- |
| ADS7830 ADC | VIN / GND | 3V3(OUT) pin 36 / GND pin 38 (STEMMA QT cable) | Yes |
| ADS7830 ADC | SDA / SCL | GP16 (pin 21) / GP17 (pin 22) (STEMMA QT cable) | Yes |
| ADS7830 ADC | AD0, AD1 to GND | address 0x48 | Yes |
| BNO085 IMU | VIN / GND | 3V3 / GND (STEMMA QT from the ADC) | Yes |
| BNO085 IMU | SDA / SCL | GP16 / GP17 (STEMMA QT from the ADC) | Yes |
| BNO085 IMU | RST | GP5 (pin 7) — required for the IMU to start | Yes |
| BNO085 IMU | SA0 low or open | address 0x4A | Yes |
| OLED (SSD1306 128×64) | VIN / GND | 3V3 / GND (STEMMA QT from the IMU) | No (serial output only) |
| OLED (SSD1306 128×64) | SDA / SCL | GP16 / GP17 (STEMMA QT from the IMU) | No |
| OLED (SSD1306 128×64) | ADDR jumper left as shipped | address 0x3D (0x3C also tried) | With the OLED |
| CAL button | button to GND | GP15 (pin 20), GND pin 18 | No (key `c`) |
| MODE button | button to GND | GP14 (pin 19), GND pin 18 | No (key `m`) |

Buttons need no resistor; the code turns on the Pico's internal pull-up.

| Finger | ADS7830 input | Resistor to 3.3 V |
| --- | --- | --- |
| Thumb | A4 | 22 kΩ |
| Index | A3 | 22 kΩ |
| Middle | A2 | 22 kΩ |
| Ring | A1 | 22 kΩ + 47 kΩ in series (69 kΩ) |
| Pinky | A0 | 22 kΩ |

Each finger is a voltage divider: the resistor runs from 3.3 V to the ADC input, and the flex sensor from the input to GND, so the reading rises as the finger bends. The dividers take 3.3 V and GND from the ADC board's VIN and GND pins. The finger-to-input map is `FINGER_CHANNELS` in `config.h`.

## Known limits and next steps

21 letters are recorded on the finished glove. M and N were recorded but removed: they were only about 3,000 apart (A–S, the closest pair kept, is about 6,100) so the glove could almost never tell them apart.

**Limits today**

- Calibration and recorded letters are lost on reset until pasted into `config.h`. Saving them to the Pico's flash would remove that step.
- Five flex sensors cannot separate letters that differ only by thumb position (A, S, E, M, N, T) or finger spread (U, V, R). M and N are left out for this reason; A–S is the weakest pair kept.
- Letters with motion (J, Z) need a gyro-based motion check that is not written yet.
- V–W (about 6,800) differ only in the ring finger; W must be recorded with the ring finger fully straight.
- In some letters a finger that should be straight reads partly bent while its neighbors are bent (index in L, B, D, K; pinky in Y). That is sensor bowing; better mounting will separate letters more than any software change.
- After recalibrating, the templates no longer match exactly (they are on the calibrated 0–255 scale). Either re-record the letters or rescale them from the old to the new calibration (0 and 255 stay as they are).
- Flex sensors must be anchored at the knuckle end only, with the tip free to slide in a sleeve; a sensor held at both ends bows when the finger straightens and its calibration span shrinks.
- The IMU stillness timing (`STILL_MS` in `imu.c`) is 50 ms; raise it if letters confirm while the hand is still settling.
- A lost IMU pauses the glove until reset; there is no reconnect by design.

**Next steps, in order**

1. Fix the flex mounting so straight fingers read near 0 in every letter, then re-record the letters that show it (L, B, D, K, Y).
2. Tune `GESTURE_MAX_DISTANCE` and the gravity weight from CSV data with all 21 letters.
3. Add U if it can be told apart from V; add J and Z with a motion check on top of I and D.
4. Optional: a held pose to switch modes without the MODE button.

**Version history** (git tags): `flex-baseline` = flex sensors only · `letters-lvw` = L, V, W recognition · `asl-keyboard-v1` / `imu-c-version` = ASL keyboard mode with the IMU code in C · `imu-cpp-version` = IMU code converted to C++ · `pre-display` = before the OLED · `display-v1` = OLED screens added. `cpp-final` (branch `cpp-version`) = last C++ version; after that `main` is plain C · `ble-v1` = Bluetooth LE keyboard + mouse merged (IMU required) · `flick-keys-v1` = space / period / Enter / Backspace from wrist flicks · `mouse-v1` = air mouse (point to move, finger buttons, clutch) · `mouse-scroll-v1` = thumb + tilt scrolling, `+` / `-` speed keys, 21 letters. To go back, run `git checkout <tag> -- .` in the project folder. The original C prototype (`legacyC_V1/`) was removed from `main` but is still in every tag up to `ble-v1` (`git checkout ble-v1 -- legacyC_V1`).
