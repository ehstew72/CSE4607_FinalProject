# ASL Glove Firmware: Code Structure Guide

> Copy of the team's Code Structure Guide doc, kept in the repo. Keep both in sync when the design changes.
>
> **This is the `c-version` branch: the firmware is written in plain C.** The `main` branch holds the same firmware in C++. File names here are the C ones (`snake_case`); the three diagrams still show the C++ file names, which map one-to-one (for example `AppStateMachine` = `app_state_machine`).

## Overview

The glove firmware runs on a Raspberry Pi Pico 2 W and works today as an **ASL keyboard over USB serial**: it reads five flex sensors and a BNO085 IMU, recognizes the letters L, V and W, and prints each recognized letter as typed text over USB serial and on a small OLED screen.

| Feature | Status |
| --- | --- |
| ASL keyboard mode (letter recognition, typed text over serial) | Working |
| Calibration (button or serial key), returns to the mode it came from | Working |
| Mode switching between ASL and mouse | Working |
| Letter templates recorded from the glove at runtime | Working |
| OLED display: mode, calibration steps, candidate letter, typed text | Working |
| IMU orientation in letter recognition | Built in, off until templates include gravity |
| Mouse mode | Placeholder: shows palm and finger direction only |
| BLE wireless | Not started |

The IMU is optional at start-up: if it does not answer after 3 tries, the glove runs on the flex sensors alone. The OLED is optional in the same way. Every value you are likely to tune is in `config.h`.

## The big picture

The code is stacked in layers, and each layer only calls the one below it.

![Code layers: main down to hardware](images/code-layers.png)

`main.c` starts everything and hands each 10 ms tick to the state machine. Only the drivers talk to the chips, so the classifier has no hardware code and can be tested on a laptop. A new device means a new driver and sensor module; the layers above it barely change.

## File-by-file guide

Each file has one job. Most day-to-day changes happen in `config.h`; the other files change only when you add a feature.

| File | Layer | What it does | Edit it when you want to… |
| --- | --- | --- | --- |
| `config.h` | Settings | Pins, timing, display settings, flex calibration, letter templates, recognition thresholds | Paste in a calibration or letter, move a pin, tune recognition or the display |
| `main.c` | Start-up | Sets up USB, the LED chip, the I2C bus (with a device scan), buttons, sensors and the OLED, then runs the main loop | Add a new device to start-up |
| `app_state_machine.h/.c` | App | The modes: ASL keyboard, mouse, calibration, recording. Serial keys, printed output, and what the OLED should show | Change what a mode does, add a mode or a key |
| `glove_display.h/.c` | App | The OLED screens for each mode, calibration steps and result banners; redraws only when something changes | Change what the screen shows |
| `gesture_classifier.h/.c` | Recognition | Distance to every template, closest letter, thresholds, stability check | Change how letters are matched |
| `flex_sensors.h/.c` | Sensors | Reads 5 fingers, normalizes to 0–255 with the calibration, low-pass filters | Change filtering or normalization |
| `imu.h/.c`, `imu_config.h` | Sensors | Reads the IMU: orientation, gravity, gyro, hand pose, "still" flag (from Alex's repo) | Turn IMU reports on or off, tune stillness |
| `ads7830.h/.c` | Driver | Talks to the ADC chip over I2C, one channel at a time | Rarely; only for ADC changes |
| `bno08x.h/.c`, `sh2/` | Driver | Talks to the BNO085 over I2C using CEVA's SH-2 library (unmodified, plain C) | Rarely |
| `ssd1306.h/.c`, `font5x7.h` | Driver | Talks to the OLED over I2C, one 128-byte page per loop pass; 5×7 pixel font | Rarely; only for a different display |
| `button.h/.c` | Hardware helper | Debounced push button: one event per press | Change debounce behaviour |
| `status_led.h/.c` | Hardware helper | LED blink patterns that never pause the program | Change LED patterns |
| `CMakeLists.txt` | Build | Lists every source file and library | Add a new `.c` file |
| `legacyC_V1/` | Archive | The original C version this project grew from; not built | Never; reference only |

## What happens every 10 ms

In ASL mode, every 10 ms tick runs the same loop as the hand-drawn ASL mode diagram, minus the wireless step.

![ASL mode pipeline: one pass every 10 ms](images/asl-pipeline.png)

- **Thresholds:** the closest distance must be at most 20000, and the runner-up letter at least 2× farther away.
- **Stable + still:** the same letter must win 30 ticks in a row (0.3 s) while the IMU reports the hand is still.
- **Typed once:** holding a letter types it once; relax or change letters to type again.

The IMU is read continuously in between ticks, so its newest values are always ready when the tick needs them.

## The state machine

The glove is always in exactly one state. The MODE button switches between ASL keyboard and mouse; the CAL button starts calibration from either mode and returns to that mode afterwards.

![App state machine: 2 modes, calibration, recording](images/state-machine.png)

No state ever pauses the program: each 10 ms tick moves the current state one small step forward, so the IMU, LED, OLED and serial keys keep working during a calibration countdown. The states are an `enum` (`app_state_t`) in `app_state_machine.h`, and each has its own `tick_...` function in `app_state_machine.c`. Every module is a `struct` plus functions that take a pointer to it, for example `flex_update(&flex)`. The MODE button is ignored while calibrating; RECORDING is a development tool for adding letters and is only reachable from ASL mode.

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
| `z` | Zero the IMU heading (for mouse mode later) | Any |
| `h` or `?` | Print the help | Any |

After `r`, the next letter typed is the letter being recorded, so `r` then `c` records the letter C.

### Reading the ASL output line

```
T 105/  0/  0 I 98/  0/  0 ... | L    475  V  93850 -> L [L] | g 130 128 250 still
# KEY: L    text: LVW
```

- **T, I, M, R, P** — thumb, index, middle, ring, pinky as raw / normalized / filtered (normalized and filtered: 0 = straight, 255 = bent).
- **L 475** — closest letter and its distance (0 = perfect match).
- **V 93850** — the closest different letter, used to catch ambiguous poses.
- **-> L** — this sample passed both checks; `-` means rejected.
- **[L]** — the stable letter: held 0.3 s while still. This is what gets typed.
- **g 130 128 250** — gravity direction from the IMU (128 = 0 g); **still / MOVING** — whether the hand is still enough to confirm a letter.
- **# KEY: L** — a letter was typed; **text:** is everything typed so far.

A distance is a squared error, so it grows fast: one finger fully wrong adds 65,025. The average error per finger is the square root of (distance ÷ 5).

### LED patterns

| LED | Meaning |
| --- | --- |
| Slow even blink (0.5 s on, 0.5 s off) | ASL keyboard mode |
| Short blip once a second | Mouse mode |
| Fast blink | Get into position (countdown) |
| Solid on | Capturing: keep holding |
| Solid for 1 s, then back to the mode pattern | Calibration or recording done |
| Rapid flicker for 1 s | Error or cancelled; previous values kept |

### OLED screens

| Screen | What it shows |
| --- | --- |
| Start-up | ADC and IMU status; "ADC NOT FOUND" while the ADC is missing |
| ASL KEYBOARD | IMU, MOVE or NO IMU at top right; the candidate letter, large; NO MATCH, HOLD... or TYPED; a match bar (fuller = closer to the letter); the last 20 typed letters |
| MOUSE | Palm and finger direction |
| CALIBRATE | Step 1/2 or 2/2; EXTEND, MAKE FIST or HOLD; countdown; "CAL btn = cancel" |
| RECORD LETTER | TYPE KEY, FORM X or HOLD X; countdown |
| Result banner (1.5 s) | CAL DONE, CAL FAILED, CANCELLED, SAVED L, TIMED OUT, ADC ERROR |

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

### Turn on hand orientation

1. With the IMU attached, re-record every letter in use (including L, V, W) so each template has real gravity values (the last three numbers are no longer all 128).
2. In `config.h`, set `GESTURE_GRAVITY_WEIGHT = 4` (equal to one finger).
3. Raise `GESTURE_MAX_DISTANCE` to about 32000, then tune.

### Tune recognition

| Setting in `config.h` | Default | Raise it if… | Lower it if… |
| --- | --- | --- | --- |
| `GESTURE_MAX_DISTANCE` | 20000 | Good letters show `-> -` with a first distance just over the limit | Relaxed or random hand poses get typed |
| `GESTURE_MARGIN_PERCENT` | 200 | Similar letters get mixed up | Clear letters are rejected as ambiguous |
| `GESTURE_STABLE_TICKS` | 30 (0.3 s) | Letters type while passing through | Typing feels slow |
| `GESTURE_GRAVITY_WEIGHT` | 0 (off) | Orientation letters get confused | Small wrist angles cause rejections |
| `GESTURE_REQUIRE_STILL` | true | — | Set false to ignore the IMU stillness check |

The most reliable way to set the threshold: switch to CSV (`o`), sign each letter several times and also relax or move between letters, then plot `best_dist` and put the threshold in the gap between the two groups.

## Wiring reference

Everything runs at 3.3 V; nothing connects to VBUS or 5 V. The ADC, IMU and OLED share one I2C bus, so SDA goes to SDA and SCL to SCL on every board. All pins are set in `config.h`.

| Part | Signal | Pico 2 W pin | Required? |
| --- | --- | --- | --- |
| ADS7830 ADC | VIN / GND | 3V3(OUT) pin 36 / any GND | Yes |
| ADS7830 ADC | SDA / SCL | GP16 (pin 21) / GP17 (pin 22) | Yes |
| ADS7830 ADC | AD0, AD1 to GND | address 0x48 | Yes |
| BNO085 IMU | VIN / GND | 3V3 / GND | No (flex-only fallback) |
| BNO085 IMU | SDA / SCL | GP16 / GP17, shared with the ADC | No |
| BNO085 IMU | RST | GP5 (pin 7) — required for the IMU to start | With the IMU |
| BNO085 IMU | SA0 low or open | address 0x4A | With the IMU |
| OLED (SSD1306 128×64) | VIN / GND | 3V3 / GND | No (serial output only) |
| OLED (SSD1306 128×64) | SDA / SCL | GP16 / GP17, shared (STEMMA QT cable works) | No |
| OLED (SSD1306 128×64) | ADDR jumper left as shipped | address 0x3D (0x3C also tried) | With the OLED |
| CAL button | button to GND | GP15 (pin 20), GND pin 18 | No (key `c`) |
| MODE button | button to GND | GP14 (pin 19), GND pin 18 | No (key `m`) |

Buttons need no resistor; the code turns on the Pico's internal pull-up.

| Finger | ADS7830 input |
| --- | --- |
| Thumb | A4 |
| Index | A3 |
| Middle | A2 |
| Ring | A1 |
| Pinky | A0 |

Each flex sensor sits in a voltage divider with its resistor. The finger-to-input map is `FINGER_CHANNELS` in `config.h`.

## Known limits and next steps

The next milestone is real per-letter templates recorded on the finished glove; the code needs no structural change for it.

**Limits today**

- Calibration and recorded letters are lost on reset until pasted into `config.h`. Saving them to the Pico's flash would remove that step.
- Five flex sensors cannot separate letters that differ only by thumb position (A, S, E, M, N, T) or finger spread (U, V, R).
- Letters that differ by orientation (G/Q, K/P, H/U) need the gravity weight turned on; letters with motion (J, Z) need a gyro-based motion check that is not written yet.
- The L, V, W templates are estimates until re-recorded.
- The IMU stillness timing (`STILL_MS` in `imu.c`) is 50 ms, while its comment says about 250 ms; raise it if letters confirm while the hand is still settling.

**Next steps, in order**

1. Calibrate on the final glove and record L, V, W; paste both into `config.h`.
2. Re-record with the IMU and turn on the gravity weight.
3. Add the orientation letters G, H, K, P, Q.
4. Add J and Z with a motion check on top of I and D.
5. Mouse mode: cursor movement from the gyro.
6. BLE keyboard output, sending keys only where a letter is typed, so a held letter sends one key.

**Version history** (git tags): `flex-baseline` = flex sensors only · `letters-lvw` = L, V, W recognition · `asl-keyboard-v1` / `imu-c-version` = ASL keyboard mode with the IMU code in C · `imu-cpp-version` = IMU code converted to C++ · `pre-display` = before the OLED · `display-v1` = OLED screens added. Branch `c-version` = the same firmware converted to plain C. To go back, run `git checkout <tag> -- .` in the project folder.
