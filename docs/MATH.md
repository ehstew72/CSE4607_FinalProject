# The Math Behind the ASL Glove

Every 10 ms the glove turns five flex-sensor voltages and the IMU's gravity reading into 8 numbers, then lets a trained random forest vote on which letter they are. This page goes through each formula in the order the code applies it, using numbers from our glove.

| Step | Formula | Code |
|---|---|---|
| 1. Voltage → ADC count | voltage divider, 8-bit ADC | `ads7830.c` |
| 2. Normalize | linear map using calibration | `flex_sensors.c` → `normalize()` |
| 3. Filter | first-order IIR low-pass | `flex_sensors.c` → `flex_update()` |
| 4. Gravity → feature | map −1 g…+1 g to 0…255 | `app_state_machine.c` → `gravity_to_feature()` |
| 5. Vote | random forest, one vote per tree | `gesture_classifier.c` → `classify()` |
| 6. Accept or reject | vote share + gap to the runner-up | `gesture_classifier.c` → `classify()` |
| 7. Confirm | N identical results in a row, hand still | `gesture_classifier.c` → `gesture_update()` |

---

## 1. Flex sensor → ADC count (voltage divider)

Each flex sensor is a resistor whose value rises as it bends. It sits in a voltage divider with a fixed 22 kΩ resistor, and the ADS7830 measures the middle point:

$$V_{out} = 3.3\,\text{V} \cdot \frac{R_{flex}}{R_{flex} + R_{fixed}}$$

The ADS7830 is an **8-bit** ADC with a 3.3 V reference, so

$$\text{raw} = \left\lfloor 255 \cdot \frac{V_{out}}{3.3\,\text{V}} \right\rfloor \qquad (0 \ldots 255,\ \text{one count} \approx 12.9\ \text{mV})$$

Working backwards from a reading gives the sensor's resistance:

$$R_{flex} = R_{fixed} \cdot \frac{\text{raw}}{255 - \text{raw}}$$

**Example (index finger, 22 kΩ):** straight reads 150 → R = 22k · 150/105 = **31 kΩ**; bent reads 188 → R = 22k · 188/67 = **62 kΩ**.

**Choosing the resistor.** The voltage swing between straight and bent is largest when

$$R_{fixed} = \sqrt{R_{straight} \cdot R_{bent}}$$

For the index finger that is √(31k · 62k) ≈ 44 kΩ. Swapping 22k for 47k would only gain about 5 counts, because the range is limited mostly by how much the sensor itself changes (here 2×).

---

## 2. Normalization (calibration)

Each sensor has a different range, so the raw count is mapped onto a common scale where **0 = straight** and **255 = fully bent**:

$$\text{norm} = \text{clamp}_{[0,\,255]}\left( 255 \cdot \frac{\text{raw} - \text{straight}}{\text{bent} - \text{straight}} \right)$$

- `straight` and `bent` come from calibration (see section 8).
- The formula also works if a sensor's reading goes *down* when bent: numerator and denominator are then both negative.
- Values past the calibrated range are **clamped** to 0 or 255.
- If |bent − straight| < 10 counts the calibration is rejected (a sensor that barely moves would make the division blow up noise).
- Computed with 32-bit integers: 255 × 255 ≈ 65 000 would overflow 8- or 16-bit maths.

**Example (index, straight = 150, bent = 188):** raw 169 → 255 · (169 − 150)/(188 − 150) = 255 · 19/38 = **127** (half bent).

---

## 3. Low-pass filter (first-order IIR / exponential moving average)

The normalized value jitters by a few counts, so each finger is smoothed with

$$y[n] = y[n-1] + \alpha \,\big(x[n] - y[n-1]\big), \qquad \alpha = \frac{1}{2^k} = \frac{1}{4}\ \ (k = 2)$$

Each new sample moves the output a quarter of the way toward the input. Dividing by a power of two lets the code use a shift instead of a slow division.

**How fast it responds** (sample period T = 10 ms):

| Property | Formula | Value |
|---|---|---|
| Time constant | τ = −T / ln(1 − α) | **≈ 35 ms** |
| Cut-off frequency | f_c ≈ 1 / (2πτ) | **≈ 4.6 Hz** |
| Time to reach 95 % of a step | n = ln(0.05) / ln(1 − α) | **≈ 10 samples = 0.1 s** |

Hand movements are slower than about 5 Hz, so the filter removes noise without making the glove feel laggy.

**Step response** (finger snaps from 0 to 255): 64 → 112 → 147 → 174 → 194 → 210 → 221 → 229 → …

**Fixed-point detail.** The state is stored ×256 (8 fractional bits) as a 16-bit integer:

$$S[n] = S[n-1] + \frac{256\,x[n] - S[n-1]}{4}, \qquad y = \left\lfloor \frac{S + 128}{256} \right\rfloor$$

Without the extra bits, an error smaller than 4 counts would divide down to 0 and the output would never quite reach the input. After calibration the filter is restarted at the current reading (`flex_reseed_filters()`) so it does not glide over from old values.

---

## 4. IMU gravity → three features

The BNO085 reports the gravity vector **g** = (g_x, g_y, g_z) in m/s² in the sensor's own frame. It tells us which way is "down" relative to the hand, i.e. the hand's orientation, with no angle wrap-around and no dependence on which way the person is facing. Each component is mapped to the same 0–255 scale as the fingers:

$$f = \text{round}\left( \left(\text{clamp}_{[-1,\,1]}\!\left(\frac{g}{9.81}\right) + 1\right) \cdot 127.5 \right)$$

| g component | Feature |
|---|---|
| −1 g (pointing straight along −axis) | 0 |
| 0 g | 128 |
| +1 g | 255 |

This is what separates **V** (hand upright, g_y feature 146) from **H** (hand sideways, g_y feature 15): same fingers, different orientation.

**Stillness** (from the IMU driver, `imu.c`): the hand counts as still once the gyroscope's rotation speed

$$|\boldsymbol{\omega}| = \sqrt{\omega_x^2 + \omega_y^2 + \omega_z^2}$$

has stayed below **20 °/s** for **50 ms**. Letters are only confirmed while the hand is still.

---

## 5. Random forest vote

The feature vector **x** = (thumb, index, middle, ring, pinky, g_x, g_y, g_z), all 0–255, goes through each of the T = 30 trees in `trained_model_data.h`. At node n a tree compares one feature with a threshold:

$$x_{f(n)} \le \theta_n \;\Rightarrow\; \text{left child}, \qquad \text{else right child}$$

until it reaches a leaf, which names one class c (a letter or `_`, "not a letter"). Each tree is at most 9 questions deep, so a tick costs at most 30 × 9 = 270 comparisons. The vote share of class c is

$$p_c = \text{round}\left(100 \cdot \frac{\#\{\text{trees voting } c\}}{T}\right) \ \%$$

The trees, features and thresholds are learned in Python (`tools/glove_ml/train.py`, scikit-learn `RandomForestClassifier`). Features are integers, so a learned threshold such as 127.5 is stored as 127 with no change in behaviour.

---

## 6. Accepting or rejecting the top letter

Let p₁ be the vote share of the top class and p₂ that of the runner-up. The top class is accepted only if it is a letter (not `_`) and

$$p_1 \ge \text{MODEL\_MIN\_PCT} \qquad\text{and}\qquad p_1 \ge p_2 + \text{MODEL\_MIN\_GAP}$$

| Setting | Value | Meaning |
|---|---|---|
| `MODEL_MIN_PCT` | 40 | at least 12 of the 30 trees agree |
| `MODEL_MIN_GAP` | 25 | at least 8 more trees than the runner-up |

**Example:** 29 trees vote L and 1 votes V: p₁ = 97 %, p₂ = 3 %. 97 ≥ 40 ✓ and 97 ≥ 3 + 25 ✓ → **accepted as L**.

---

## 7. Confirming a letter (stability)

An accepted letter is typed only after it wins

$$N = 30 \text{ consecutive ticks} \;\Rightarrow\; 30 \times 10\ \text{ms} = 0.3\ \text{s}$$

while the IMU reports the hand is still (section 4). It is typed **once**; the same letter types again only after the result changes (relax the hand, or sign another letter).

---

## 8. Calibration (averaging)

Calibration averages many samples to cancel noise. For n samples the rounded mean is

$$\bar{x} = \left\lfloor \frac{\sum_{j=1}^{n} x_j + n/2}{n} \right\rfloor$$

n = 50 raw readings (0.5 s) with fingers straight → `straight`; 50 with a fist → `bent`. Averaging n samples reduces random noise by √n ≈ 7×. All five fingers must move at least 10 counts, otherwise the old calibration is kept.

---

## 9. OLED match bar

The bar on the ASL screen shows the top letter's vote share p₁, rounded down to a multiple of 10 (empty when `_` wins). Rounding to 10 % steps stops tiny changes from redrawing the screen.

---

## Quick reference

| Symbol | Meaning | Value / range |
|---|---|---|
| raw | ADC count | 0–255 |
| straight, bent | calibration points per finger | from `config.h` |
| norm | normalized bend | 0 (straight) – 255 (bent) |
| α | filter coefficient | 1/4 |
| τ | filter time constant | ≈ 35 ms |
| x | feature vector | 8 features, 0–255 |
| T | trees in the forest | 30 |
| p₁, p₂ | vote share of the top class and the runner-up | 0–100 % |
| MODEL_MIN_PCT | minimum vote share | 40 % |
| MODEL_MIN_GAP | minimum lead over the runner-up | 25 % |
| N | ticks to confirm | 30 (0.3 s) |
