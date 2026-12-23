// Test pierscienia WS2812B (24 diody) na ESP32-S3
// DI -> GPIO 47 (przez 330 ohm), 5V -> 5V, GND -> GND
// Wolne od: mikrofonow (1,2,4,10), L298N (9,12,13,14,20,21), wbudowanej diody (38)

#include <Adafruit_NeoPixel.h>

#define PIN_LED   47
#define NUM_LEDS  24
#define BRIGHT    40   // max 255, na zasilaniu z USB trzymaj nisko

Adafruit_NeoPixel ring(NUM_LEDS, PIN_LED, NEO_GRB + NEO_KHZ800);

// 1) Tecza krecaca sie w kolko
void rainbowSpin(int ms) {
  unsigned long t0 = millis();
  uint16_t hue = 0;
  while (millis() - t0 < ms) {
    for (int i = 0; i < NUM_LEDS; i++) {
      uint16_t h = hue + i * 65536L / NUM_LEDS;
      ring.setPixelColor(i, ring.gamma32(ring.ColorHSV(h)));
    }
    ring.show();
    hue += 256;
    delay(10);
  }
}

// 2) Kometa z ogonem, zmienia kolor co okrazenie
void comet(int ms) {
  unsigned long t0 = millis();
  int pos = 0;
  uint16_t hue = 0;
  while (millis() - t0 < ms) {
    for (int i = 0; i < NUM_LEDS; i++) {   // wygaszanie ogona
      uint32_t c = ring.getPixelColor(i);
      uint8_t r = ((c >> 16) & 0xFF) * 3 / 4;
      uint8_t g = ((c >> 8) & 0xFF) * 3 / 4;
      uint8_t b = (c & 0xFF) * 3 / 4;
      ring.setPixelColor(i, r, g, b);
    }
    ring.setPixelColor(pos, ring.ColorHSV(hue));
    ring.show();
    pos = (pos + 1) % NUM_LEDS;
    if (pos == 0) hue += 10000;
    delay(35);
  }
}

// 3) "Radar": swieci w strone podanego kata (0-360), sasiednie diody slabiej
//    Ta funkcja przyda sie pozniej do pokazywania kierunku dzwieku
void showDirection(float angleDeg) {
  ring.clear();
  int idx = (int)round(angleDeg / (360.0 / NUM_LEDS)) % NUM_LEDS;
  ring.setPixelColor(idx, 0, 255, 0);
  ring.setPixelColor((idx + 1) % NUM_LEDS, 0, 40, 0);
  ring.setPixelColor((idx + NUM_LEDS - 1) % NUM_LEDS, 0, 40, 0);
  ring.show();
}

void radarDemo(int ms) {
  unsigned long t0 = millis();
  float a = 0;
  while (millis() - t0 < ms) {
    showDirection(a);
    a += 5;
    if (a >= 360) a -= 360;
    delay(30);
  }
}

void setup() {
  ring.begin();
  ring.setBrightness(BRIGHT);
  ring.clear();
  ring.show();
}

void loop() {
  rainbowSpin(5000);
  comet(5000);
  radarDemo(5000);
}
