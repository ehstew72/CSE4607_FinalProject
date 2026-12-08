# ASL Glove (CSE4607 Final Project)

Firmware for a sign-language glove on a **Raspberry Pi Pico 2 W**, written in **C**. (An earlier C++ version of the same firmware is kept on the `cpp-version` branch / `cpp-final` tag for reference.) Five flex sensors (through an ADS7830 ADC) and a BNO085 IMU read the hand; the glove recognizes ASL letters and types them over USB serial and on a small OLED screen. A second mode (air mouse) is planned.

**Current state:** ASL keyboard mode recognizes L, V, W, H, O and T (with IMU orientation); calibration, mode switching, letter recording and the OLED work. Mouse mode is a placeholder; Bluetooth output is not started.

## Hardware

| Part | Connection |
| --- | --- |
| ADS7830 ADC (0x48) + 5 flex sensors | I2C0: SDA GP16, SCL GP17 · thumb A4, index A3, middle A2, ring A1, pinky A0 |
| BNO085 IMU (0x4A), optional | same I2C bus · **RST → GP5** |
| SSD1306 128×64 OLED (0x3D/0x3C), optional | same I2C bus (STEMMA QT) |
| CAL button / MODE button | GP15 / GP14 to GND |

Full wiring table: [docs/CODE_STRUCTURE.md](docs/CODE_STRUCTURE.md#wiring-reference).

## Build and flash

Open the folder in VS Code with the **Raspberry Pi Pico** extension (Pico SDK 2.3.0), then use **Compile Project** and **Run Project**. If flashing fails, hold **BOOTSEL** while plugging the Pico in and run again.

## Quick start

1. Open a serial monitor on the Pico's USB port.
2. Calibrate: press CAL (or type `c`), hold fingers straight, then make a fist.
3. Sign L, V or W and hold it for about 0.3 s: it appears as `# KEY: L` and on the OLED.
4. Add a letter: type `r`, then the letter, and hold the pose. Paste the printed line into `config.h` to keep it.

Type `h` for all serial keys.

## Documentation

- [docs/CODE_STRUCTURE.md](docs/CODE_STRUCTURE.md) — how the code is organized, the state machine, keys, OLED screens, tuning and wiring.
- [docs/MATH.md](docs/MATH.md) — the formulas: normalization, low-pass filter, squared Euclidean distance, thresholds.
- `config.h` — every pin, threshold, calibration value and letter template.

## Credits

IMU driver (`bno08x`, `imu`) adapted from Alex's IMU repo. `sh2/` is CEVA's SH-2 sensor hub library (Apache-2.0, see `sh2/include/NOTICE.txt`).
