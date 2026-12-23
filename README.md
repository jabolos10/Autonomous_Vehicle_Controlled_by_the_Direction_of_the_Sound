<p align="center">
  <img src="docs/images/banner.png" alt="Autonomous Vehicle Controlled by the Direction of the Sound" width="100%">
</p>

<p align="center">
  <img src="https://img.shields.io/badge/ESP32--S3-Arduino%20C%2B%2B-E7352C?logo=espressif&logoColor=white" alt="ESP32-S3">
  <img src="https://img.shields.io/badge/Microphones-4%C3%97%20MAX4466-2ea44f" alt="4x MAX4466">
  <img src="https://img.shields.io/badge/Method-phase%20difference%20%40%20440%20Hz-7fb2ff" alt="Phase method">
  <img src="https://img.shields.io/badge/Schematics-KiCad-314CB0?logo=kicad&logoColor=white" alt="KiCad">
  <a href="https://youtu.be/AIE5EW3JA3c"><img src="https://img.shields.io/badge/YouTube-Showreel-FF0000?logo=youtube&logoColor=white" alt="Showreel"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-lightgrey" alt="MIT"></a>
</p>

<p align="center">
  <b>SoundCar</b> is a small robot car that finds a sound source with four microphones and drives to it.<br>
  It hears a 440&nbsp;Hz tone, works out the angle from the phase difference between the microphones and follows the source when it moves.
</p>

<p align="center">
  <a href="#demo">Demo</a> ·
  <a href="#v1--v2">v1 → v2</a> ·
  <a href="#how-it-works">How it works</a> ·
  <a href="#driving-modes">Driving modes</a> ·
  <a href="#results">Results</a> ·
  <a href="#hardware">Hardware</a> ·
  <a href="#getting-started">Getting started</a> ·
  <a href="#repository-structure">Structure</a>
</p>

---

## Demo

<p align="center">
  <img src="docs/images/chase_mode.gif" alt="Chase mode: the car follows a phone playing a 440 Hz tone" width="100%">
  <br><sub><b>Chase mode.</b> A phone plays a 440&nbsp;Hz tone and is moved around the car. The car computes the angle 10 times a second and drives after it. The panel on the right is the car's own web page.</sub>
</p>

<table>
  <tr>
    <td align="center" width="33%">
      <a href="https://youtu.be/AIE5EW3JA3c"><img src="https://img.youtube.com/vi/AIE5EW3JA3c/hqdefault.jpg" alt="Showreel"></a><br>
      <b>Showreel</b><br><sub>the whole project in a few minutes</sub>
    </td>
    <td align="center" width="33%">
      <a href="https://youtu.be/kn0XofJF88k"><img src="https://img.youtube.com/vi/kn0XofJF88k/hqdefault.jpg" alt="Chase with the web page"></a><br>
      <b>Chase mode</b><br><sub>the car next to its web page</sub>
    </td>
    <td align="center" width="33%">
      <a href="https://youtu.be/5yd4vuqr3nw"><img src="https://img.youtube.com/vi/5yd4vuqr3nw/hqdefault.jpg" alt="Chase with readings"></a><br>
      <b>Chase mode</b><br><sub>with live microphone readings</sub>
    </td>
  </tr>
</table>

---

## v1 → v2

The first version was my semester project. It used KY-037 modules and could only tell one of four sides, and only when you blew straight into a microphone. Version 2 is the work done for my engineering thesis: new microphones, a real angle instead of four directions, encoders on the wheels and a mode that follows a moving source.

<table>
  <tr>
    <td align="center" width="50%"><img src="docs/photos/v1_car.jpg" alt="SoundCar v1" height="300"><br><sub><b>v1</b>: KY-037 modules, one RGB LED</sub></td>
    <td align="center" width="50%"><img src="docs/photos/car_front.jpg" alt="SoundCar v2" height="300"><br><sub><b>v2</b>: MAX4466 in cardboard pods, LED ring, encoders</sub></td>
  </tr>
</table>

| | **v1** | **v2** |
|---|---|---|
| Microphones | 4× KY-037, comparator output 0/1 and a weak analog output | 4× **MAX4466** preamplifiers, full waveform into the ADC, cardboard pods |
| What it reacts to | air blown at a microphone from about 15&nbsp;cm | **claps from 2&nbsp;m (40/40)**, a phone tone from 0.5–1&nbsp;m |
| Direction | one of 4 sides | **exact angle** from the phase at 440&nbsp;Hz, **5.9° mean error** (max. 11°) |
| Turning | for a set time (0.6&nbsp;s), depends on battery and floor | by a number of **encoder pulses** (500 per wheel turn), calibrated on the floor |
| Modes | listen → move → repeat | Drive, Stay in place, **Follow live**, **Chase** |
| Feedback | one RGB LED, simple page | **24-LED ring** pointing at the sound, new web dashboard with logs |
| Supply | two supplies, wires too long | same two supplies, wires shortened and kept away from the microphones |

---

## How it works

### 1. Reading four microphones with one ADC

The ESP32-S3 has one ADC, so the microphones are read **one after another**: L, R, F, B. One round of four takes about **0.25&nbsp;ms**, which gives about **3,900 samples per second per microphone**. Every sample gets its own time stamp from `micros()`, so the program knows exactly when each microphone was read.

<p align="center"><img src="docs/images/sampling_round.png" alt="Sequential sampling" width="85%"></p>

### 2. Loudness: which side?

For claps and for a 3&nbsp;kHz tone the car looks at **loudness**. In 50&nbsp;ms windows it takes peak-to-peak of every microphone, multiplies it by that microphone's gain factor and picks the loudest one. The cardboard pods make each microphone hear mostly its own side.

### 3. Phase at 440&nbsp;Hz: what exact angle?

For the angle the car listens to a **440&nbsp;Hz tone**. A sound coming from the side reaches one microphone of a pair a bit earlier than the other. At 440&nbsp;Hz that delay shows up as a **shift between the two sine waves**.

<p align="center"><img src="docs/images/phase_pairs.png" alt="Phase difference between microphone pairs" width="100%"></p>

- For every microphone the program fits a sine wave `a·sin(ωt) + b·cos(ωt) + c` to its samples (least squares, 9 running sums, the actual time of every sample).
- From `a` and `b` it gets the **amplitude** `√(a² + b²)` and the **phase** `atan2(b, a)`.
- The phase differences of the two pairs give the angle:

```
ΔRL = φR − φL ≈ 106° · sin θ
ΔFB = φF − φB ≈ 106° · cos θ          (106° = 360° · 440 Hz · 0.23 m / 343 m/s)

θ = atan2(ΔRL, ΔFB)
```

- A calibration on the test stand removes the constant offsets of the car body and pods (`p_RL = −8°`, `p_FB = +6°`, scale `k = 1.1`). When the F–B difference is near ±180°, the louder of F and B decides between front and back.
- With 23&nbsp;cm between the microphones the result is unambiguous only below **about 745&nbsp;Hz**, so 440&nbsp;Hz is a safe choice. At 3&nbsp;kHz the phase wraps and this method does not work, which is why loudness is used there.

<details>
<summary><b>Program flow</b> (click to open)</summary>
<br>
<p align="center"><img src="docs/images/firmware_flow.png" alt="Firmware flow" width="100%"></p>
</details>

---

## Driving modes

| Mode | What the car does |
|---|---|
| **Drive** | Signals with the ring, listens for 4&nbsp;s, turns by the computed angle using the encoders and drives about 40&nbsp;cm towards the sound. Then repeats. |
| **Stay in place** | Listens and shows the direction on the ring and the page, but does not move. Used for the tests. |
| **Follow live** | Stands still and listens all the time. The angle on the ring follows a moving speaker (about 0.7&nbsp;s of memory). |
| **Chase** | Drives after the tone without stopping. A new angle every 100&nbsp;ms, smooth steering (PWM 210 ± 2 per degree), turning on the spot when the sound is more than **45°** to the side, stopping when the tone gets very loud. |

<p align="center">
  <img src="docs/images/drive_sequence.jpg" alt="Drive mode sequence" width="100%">
  <br><sub><b>Drive mode.</b> The sound comes from behind at a side. The car turns by the computed angle and reaches the phone.</sub>
</p>

---

## Live web dashboard

The car runs its own Wi-Fi access point and web server, so no router or app is needed. The page shows the four microphones, the computed angle, the car's state and the decision log. The driving settings can be changed on the page and are saved in the car.

<table>
  <tr>
    <td width="72%" valign="top"><img src="docs/photos/dashboard_desktop.jpg" alt="Dashboard on a laptop"></td>
    <td width="28%" valign="top"><img src="docs/photos/dashboard_phone.jpg" alt="Dashboard on a phone"></td>
  </tr>
</table>

| Page | What is there |
|---|---|
| `/` | the dashboard: microphones, angle, state, mode buttons |
| `/settings` | driving and Chase settings, saved in flash |
| `/moves` | log of decisions and moves |
| `/noise` | noise log, used for the electrical checks |
| `/data` | JSON with the current readings (polled by the page) |

---

## Results

All tests were done with a phone as the speaker, in an ordinary room. The raw CSV files are in [`data/`](data).

<table>
  <tr>
    <td align="center" width="34%"><img src="docs/images/result_car_angle_errors.png" alt="Angle computed by the car"><br><sub><b>Angle on the car, 440&nbsp;Hz, 0.5&nbsp;m.</b><br>Circle: where the speaker stood. Dots: what the car computed. <b>Mean error 5.9°</b>, max. 11°.</sub></td>
    <td align="center" width="33%"><img src="docs/images/result_polar_clap_pods.png" alt="Claps polar pattern"><br><sub><b>Claps, 1&nbsp;m, with pods.</b><br>12/12 directions, 66/66 claps won by the right microphone.</sub></td>
    <td align="center" width="33%"><img src="docs/images/result_polar_3khz_pods.png" alt="3 kHz polar pattern"><br><sub><b>3&nbsp;kHz tone, 0.5&nbsp;m, with pods.</b><br>12/12 directions, 23/23 measurements.</sub></td>
  </tr>
</table>

<p align="center">
  <img src="docs/images/result_phase_errors.png" alt="Error of every phase measurement" width="85%">
  <br><sub>Error of every single measurement of the phase method at the 12 positions. With pods on the car the error stays within ±11°, bare microphones on the stand reach up to 29°.</sub>
</p>

| | 440&nbsp;Hz tone | 3&nbsp;kHz tone | Claps |
|---|---|---|---|
| **Loudest microphone** | side usually right, small margin, 27° mean error | ✅ 12/12 directions, 8/8 on the car | ✅ 12/12 directions, 66/66 with pods, 40/40 from 2&nbsp;m |
| **Phase difference** | ✅ **5.9°** mean error on the car (max. 11°) | ❌ about 69° error, the phase wraps | not possible, a clap has no single frequency |

**In short:** each method needs its own frequency. A short wave (3&nbsp;kHz) works for loudness, a long one (below about 745&nbsp;Hz) for the phase. In Drive mode the car reached the phone from every tested position, and in Chase mode it followed a phone carried around the room.

<details>
<summary><b>Measurements in numbers</b> (click to open)</summary>
<br>

| | |
|---|---|
| Sound measurements (test stand, claps, car decisions) | **676** |
| Of them on the POLAR_TEST stand, 3&nbsp;s each from four microphones | **440** |
| Encoder readings every 100&nbsp;ms in 42 drive runs | **595** |
| Rows of the noise log in five conditions | **141** |

</details>

---

## Hardware

<table>
  <tr>
    <td align="center" width="33%"><img src="docs/photos/car_pods.jpg" alt="Car with pods" height="260"><br><sub>The car with the microphone cross</sub></td>
    <td align="center" width="33%"><img src="docs/photos/mic_cross_top.jpg" alt="Microphone cross from above" height="260"><br><sub>Cross with 23&nbsp;cm between microphones and the LED ring</sub></td>
    <td align="center" width="33%"><img src="docs/photos/mic_pod_3d.png" alt="Microphone pod" height="260"><br><sub>Cardboard pod around each microphone</sub></td>
  </tr>
</table>

| Part | Role |
|---|---|
| **Waveshare ESP32-S3-DEV-KIT-N8R8** | sampling, sine fit, angle, motors, Wi-Fi access point and web page |
| **4× MAX4466** microphone preamplifiers | left, right, front, back, on a cross with 23&nbsp;cm spacing, supplied from 3V3 |
| **Cardboard pods** | make each microphone hear mostly its own side |
| **L298N** dual H-bridge | drives the two motors |
| **2× JGA25-370** gear motors with encoders | differential drive, 500 encoder pulses per wheel turn |
| **WS2812B ring, 24 LEDs** | points at the sound, shows the state |
| **Power bank → USB-C** | supply of the electronics |
| **4× AA** | supply of the motors, common ground with the ESP32 |

<details>
<summary><b>Pin map</b> (click to open)</summary>
<br>

| Signal | ESP32-S3 pin |
|---|---|
| Microphones L, R, F, B | GPIO 1, 2, 4, 10 (ADC1) |
| L298N ENA, IN1, IN2 (left motor) | GPIO 20, 14, 13 |
| L298N ENB, IN3, IN4 (right motor) | GPIO 21, 12, 9 |
| Encoders left, right | GPIO 5, 6 |
| LED ring data | GPIO 11 |
| RGB LED on the board | GPIO 38 |

</details>

### Schematics

The full schematic is drawn in KiCad in two versions: [**every wire drawn**](hardware/kicad/SoundCar_v2_B_wired) and [**modules joined by labels**](hardware/kicad/SoundCar_v2_A_labels). Two more sheets show the inside of a microphone module and of one L298N channel. The netlist exported from KiCad matches the pins in the firmware.

<p align="center">
  <a href="docs/images/schematic_v2_wired.png"><img src="docs/images/schematic_v2_wired.png" alt="SoundCar v2 schematic" width="100%"></a>
  <br><sub>Click to open in full size. PDF versions: <a href="hardware/kicad/SoundCar_v2_B_wired/SoundCar_v2_B_wired.pdf">wired</a> · <a href="hardware/kicad/SoundCar_v2_A_labels/SoundCar_v2_A_labels.pdf">labels</a></sub>
</p>

<table>
  <tr>
    <td align="center" width="50%"><a href="docs/images/schematic_mic_module.png"><img src="docs/images/schematic_mic_module.png" alt="Microphone module"></a><br><sub>Inside one MAX4466 module</sub></td>
    <td align="center" width="50%"><a href="docs/images/schematic_l298n_channel.png"><img src="docs/images/schematic_l298n_channel.png" alt="L298N channel"></a><br><sub>Inside one L298N channel</sub></td>
  </tr>
</table>

### Tests and checks

<table>
  <tr>
    <td align="center" width="33%"><img src="docs/photos/polar_test_outdoor.jpg" alt="Polar test outdoors"><br><sub>POLAR_TEST stand outdoors</sub></td>
    <td align="center" width="33%"><img src="docs/photos/scope_tone_20cm.jpg" alt="Oscilloscope"><br><sub>440&nbsp;Hz from 20&nbsp;cm on the oscilloscope</sub></td>
    <td align="center" width="33%"><img src="docs/photos/led_ring.jpg" alt="LED ring"><br><sub>LED ring pointing at the sound</sub></td>
  </tr>
</table>

---

## Getting started

1. Install the [Arduino IDE](https://www.arduino.cc/en/software) and the [ESP32 board package](https://github.com/espressif/arduino-esp32).
2. In the Library Manager install **Adafruit NeoPixel**. `WiFi`, `WebServer` and `Preferences` come with the ESP32 package.
3. Open [`firmware/SoundCar_v2/SoundCar_v2.ino`](firmware/SoundCar_v2/SoundCar_v2.ino).
4. Choose the board **ESP32S3 Dev Module**, pick the port and upload.
5. Connect to the Wi-Fi network **`ESP32_Microfon`** (password `12345678`) and open **http://192.168.4.1**.
6. Choose the mode on the page. For the angle, play a **440&nbsp;Hz tone** from a phone (any tone generator app).

> [!NOTE]
> The code comments are in Polish. The names of functions and variables, the web page and this README are in English.

### Test programs

| Program | What it is for |
|---|---|
| [`POLAR_TEST`](tools/POLAR_TEST) | test stand: 12 positions every 30°, sine fit for every microphone, CSV export |
| [`MIC_TEST`](tools/MIC_TEST) | level, offset, clipping and sampling rate of each microphone |
| [`ENC_TEST`](tools/ENC_TEST) | encoders, PWM frequency, straight driving and turns |
| [`RING_TEST`](tools/RING_TEST) | does the LED ring disturb the microphones |
| [`RAW_DUMP`](tools/RAW_DUMP) | raw samples of all four microphones with time stamps |

---

## Repository structure

```
.
├── firmware/
│   ├── SoundCar_v2/          # the car: all modes, sine fit, LED ring, web page, logs
│   └── legacy_v1/            # first version (KY-037), kept for comparison
├── tools/                    # test programs: POLAR_TEST, MIC_TEST, ENC_TEST, RING_TEST, RAW_DUMP
├── hardware/
│   ├── kicad/                # KiCad schematics of v2 (wired and labels) + PDFs
│   └── firmware_flow.pdf     # block diagram of the program
├── data/
│   ├── measurements/         # CSV files of every measurement series
│   ├── electrical_checks/    # noise log and raw samples (20 Dec)
│   └── measurements_all.xlsx # all series in one spreadsheet
└── docs/
    ├── images/               # banner, GIF, charts, schematics
    ├── photos/               # photos of the car, tests and dashboard
    └── v1/                   # report and drawings of the first version
```

---

## Limitations and next steps

- The ADC reads the microphones one after another, so time-difference methods for any sound (claps, speech) are not possible. Sampling all four at once (ADC with DMA, I2S microphones or an external ADC) would open the way to GCC-PHAT.
- A phone speaker is weak compared with a clap. Further than about 1&nbsp;m, reflections in a room matter more.
- Calibration at more points, ideally on a turntable, would remove the offset of up to about 10° in some directions.
- A tracking filter (e.g. Kalman) would make Chase smoother.

---

## Author

**Oskar Jabłonowski**, Automatic Control and Robotics, Poznań University of Technology<br>
Engineering thesis supervisor: **Bartłomiej Wicher, PhD**

[GitHub](https://github.com/jabolos10) · [LinkedIn](https://www.linkedin.com/in/oskar-jab%C5%82onowski-669924281/)

## License

[MIT](LICENSE)
