# ASL Glove (CSE4607 Final Project)

Firmware for a sign-language glove on a **Raspberry Pi Pico 2 W**, written in **C**. (An earlier C++ version of the same firmware is kept on the `cpp-version` branch / `cpp-final` tag for reference.) Five flex sensors (through an ADS7830 ADC) and a BNO085 IMU read the hand; the glove recognizes ASL letters and types them on a computer as a **Bluetooth keyboard**, and also shows them over USB serial and on a small OLED screen. A second mode turns the glove into a Bluetooth **air mouse**.

**Current state:** ASL keyboard mode recognizes 21 letters (A, B, C, D, E, F, G, H, I, K, L, O, P, Q, R, S, T, V, W, X and Y; with IMU orientation) and types them over Bluetooth; quick wrist flicks with an open hand type space, period, Enter and Backspace; calibration, mode switching, letter recording and the OLED work. Mouse mode is an air mouse: point to move the cursor, bend the index (left) or middle (right) finger to click or drag, bend the pinky to pause the cursor, bend the thumb and tilt to scroll; serial `+` / `-` change the cursor speed.

## Hardware

| Part | Connection |
| --- | --- |
| ADS7830 ADC (0x48) + 5 flex sensors | I2C0: SDA GP16, SCL GP17 · thumb A4, index A3, middle A2, ring A1, pinky A0 |
| BNO085 IMU (0x4A), **required** | same I2C bus · **RST → GP5** |
| SSD1306 128×64 OLED (0x3D/0x3C), optional | same I2C bus (STEMMA QT) |
| CAL button / MODE button | GP15 / GP14 to GND |

Full wiring table: [docs/CODE_STRUCTURE.md](docs/CODE_STRUCTURE.md#wiring-reference).

## Build and flash

Open the folder in VS Code with the **Raspberry Pi Pico** extension (Pico SDK 2.3.1; `CMakeLists.txt` uses picotool 2.3.0, change `picotoolVersion` if you only have 2.3.1), then use **Compile Project** and **Run Project**. If flashing fails, hold **BOOTSEL** while plugging the Pico in and run again.

## Quick start

1. Open a serial monitor on the Pico's USB port.
2. Calibrate: press CAL (or type `c`), hold fingers straight, then make a fist.
3. Pair the glove (below) and click into a text box on the computer.
4. Sign L, V or W and hold it for about 0.3 s: `l` is typed on the computer, and it appears as `# KEY: L` and on the OLED.
5. Flick keys: with the hand open, flick the fingertips toward the pinky side (space), thumb side (Backspace), back of the hand (period) or palm side (Enter).
6. Add a letter: type `r`, then the letter, and hold the pose. Paste the printed line into `config.h` to keep it.

Type `h` for all serial keys.

## Bluetooth keyboard + mouse

The glove advertises as **ASL Glove**. Pair it from the computer's Bluetooth settings (no PIN). It is one device that is both a keyboard and a mouse, and the computer reconnects by itself after a reboot. If pairing breaks after reflashing, remove "ASL Glove" from the computer's Bluetooth list and pair again.

- Serial shows `# BLE: advertising / connected, pairing / ready`; the OLED shows `BT` top right once ready (`--` before).
- Each recognized letter is typed once, in lowercase. `# KEY:` lines end with `(BLE: sent)` or why it was not sent.
- Mouse mode (`m` or the MODE button): point to move; index = left button, middle = right button (hold = drag), pinky = clutch, thumb + tilt up/down = scroll. Serial keys: `+` / `-` cursor speed; test keys `i` `j` `k` `l` move, `[` / `]` click. After first flashing the scroll version, re-pair "ASL Glove" (the mouse report gained a wheel).

## IMU required

The glove does not run without the IMU, and it never reconnects to it on its own:

- **At start-up** it waits for the IMU and prints `IMU not responding ... glove paused` every second (OLED: IMU NOT FOUND).
- **If the IMU stops sending** for 0.5 s while running, the glove pauses: no letters, no Bluetooth input, no calibration. Serial prints `glove PAUSED` every 5 s, the OLED shows PAUSED and the LED flickers. Fix the wiring and press reset.

## Project layout

Each device has its own folder under `src/devices/`; everything is listed in `CMakeLists.txt`.

```
src/
├── main.c                 start-up + main loop
├── config.h               every pin, threshold, calibration value and letter template
├── app/                   app_state_machine: modes, serial keys, output
├── recognition/           gesture_classifier (distance, thresholds, stability), flick_detector (wrist flicks) - no hardware
└── devices/
    ├── flex/              ads7830 (ADC driver), flex_sensors (calibrate, normalize, filter)
    ├── imu/               bno08x (driver), imu (pose, gravity, still), imu_config.h, sh2/ (CEVA library)
    ├── oled/              ssd1306 (driver), font5x7.h, glove_display (screens)
    ├── ble/               ble_hid (keyboard + mouse), glove_gatt.gatt, btstack_config.h
    └── board/             button, status_led (Pico GPIO + on-board LED)
docs/                      CODE_STRUCTURE.md, MATH.md, images/
```

## Documentation

- [docs/CODE_STRUCTURE.md](docs/CODE_STRUCTURE.md) — how the code is organized, the state machine, keys, OLED screens, tuning and wiring.
- [docs/MATH.md](docs/MATH.md) — the formulas: normalization, low-pass filter, squared Euclidean distance, thresholds.
- `src/config.h` — every pin, threshold, calibration value and letter template.

## Credits

IMU driver (`bno08x`, `imu`) and Bluetooth keyboard/mouse (`ble_hid`) from Alex's repo; `ble_hid.c` is built from BlueKitchen's BTstack HOG keyboard and mouse demos (BlueKitchen license, see the file header). `sh2/` is CEVA's SH-2 sensor hub library (Apache-2.0, see `sh2/include/NOTICE.txt`).
