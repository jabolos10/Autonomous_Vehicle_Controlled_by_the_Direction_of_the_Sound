# Data

Raw results of every measurement series used in the results. Each CSV starts with a header row; some start with a `#` comment line that describes the units. Short notes (`*_NOTES.txt`) say what was special about a series and which rows were left out.

Amplitudes are in ADC units (0–4095 scale) after the gain factors, phases in degrees, angles in degrees clockwise from the front (0° = front, 90° = right).

## measurements/

| Date | File | What | Result |
|---|---|---|---|
| 26.10 | `direction_test_2m_summary.csv` | claps from 2 m, 4 directions, four setups | bare 13/40, pods 32/40, pods + gain factors 40/40, with a 1 kHz high-pass 29/40 |
| 19.11 | `tone_1k_pods_indoor_1m_v1.csv`, `_v2.csv` | 1 kHz, pods, 1 m | about 9/12, reflections |
| 28.11 | `enc_test_2811*.csv` | encoders, PWM, turns | 500 pulses per wheel turn, PWM at 300 Hz works best |
| 29.11 | `tone_1khz_pods_indoor_0p5m_2911.csv` | 1 kHz, pods, 0.5 m | 4/12 |
| 29.11 | `tone_1khz_pods_indoor_0p5m_blanket_2911.csv` | 1 kHz, pods, 0.5 m, blankets | about 7/12 |
| 29.11 | `tone_3khz_pods_indoor_0p5m_blanket_2911.csv` (+ `_clean_avg`, `EXCLUDED_README`) | 3 kHz, pods, 0.5 m | 12/12 |
| 29.11 | `tone_3khz_pods_indoor_1m_blanket_2911.csv` | 3 kHz, pods, 1 m, blankets only | 9/12, misses at 60°, 90°, 210° |
| 29.11 | `tone_3khz_pods_indoor_1m_blanket_pillows_2911.csv` | 3 kHz, pods, 1 m, blankets and pillows | 12/12 |
| 30.11 | `polar_3011_all.csv` | all POLAR_TEST measurements of 30.11 | see `polar_3011_NOTES.txt` |
| 30.11 | `clap_pods_1m_3011.csv` | claps, pods, 1 m, 12 angles | 12/12, 66/66 above the threshold |
| 30.11 | `clap_bare_1m_3011.csv` | claps, bare microphones, 1 m | 12/12, 67/71 above the threshold |
| 30.11 | `tone_440_pods_0p5m_3011.csv` | 440 Hz, pods, 0.5 m, phase method | stand data for the phase calibration |
| 30.11 | `tone_440_bare_0p5m_3011.csv` | 440 Hz, bare, 0.5 m, phase method | 9.2° mean error after calibration |
| 30.11 | `tone_3khz_bare_0p5m_3011.csv` | 3 kHz, bare, 0.5 m | 12/12 by loudness; phase does not work at 3 kHz |
| 30.11 | `car_tone3k_clap_decisions_3011.csv`, `car_tone_clap_decisions_0p5m_3011.csv` | decisions of the car itself, motors off | tone 8/8, claps 8/8 |
| 01.12 | `car_angle440_bench_0112.csv` | car in Angle 440 Hz mode, pods, 0.5 m, 12 positions | 5.9° mean error, max. 11° |

`stats_all_series.py` computes the hit rates and errors of every series from these files.

## electrical_checks/

| File | What |
|---|---|
| `noise_summary_A1-A4.csv` | microphone noise in five conditions (silence with and without the motor battery, car stopped, motors running, ESP32 on laptop USB) from the `/noise` log |
| `raw_dump_20-12.csv` | raw samples of all four microphones with `micros()` time stamps (RAW_DUMP) |

## measurements_all.xlsx

All series in one spreadsheet (sheet names and notes in Polish).
