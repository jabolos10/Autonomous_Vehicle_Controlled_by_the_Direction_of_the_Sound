// ============================================================
//  MIC_TEST v2 – test mikrofonow, ringu i kierunku (autko nie jedzie)
//  To NIE jest kod autka. Silniki sa wylaczone na sztywno (piny L298N = LOW).
//
//  Pomiar dokladnie jak w AUTKO_SOUND: okno 50 ms, glosnosc = szczyt - dolek,
//  te same mnozniki MIC_GAIN i ten sam prog (450 bez filtra, 300 z filtrem).
//
//  Co robi:
//   - sam wykrywa kazde klasniecie i zapisuje szczyty 4 mikrofonow
//     (surowe i po filtrze 1 kHz naraz), kto wygral i czy trafil
//   - ring pokazuje zwyciezce kolorem jak w autku:
//       lewo zolty, prawo niebieski, przod zielony, tyl czerwony
//   - test ringu: OFF / LISTEN (jak przy zbieraniu) / BLINK (jak sygnal)
//     i poziom ciszy w kazdym trybie
//   - strona: WiFi ESP32_MicTest, haslo 12345678, adres 192.168.4.1
//   - Serial Monitor 115200: linia CLAP (CSV) po kazdym klasnieciu,
//     linia NOISE co 5 s
//   - lista klasniec zapisuje sie w pamieci flash ESP32 (LittleFS),
//     wiec nie znika po wylaczeniu zasilania. Kasuje ja przycisk "Clear all"
// ============================================================

#include <WiFi.h>
#include <WebServer.h>
#include <Adafruit_NeoPixel.h>
#include <LittleFS.h>

// ===== MIKROFONY (jak w autku) =====
const int   NUM_MICS = 4;
const int   MIC_PINS[NUM_MICS]  = {1, 2, 4, 10};                 // lewy, prawy, przod, tyl
const char* MIC_NAMES[NUM_MICS] = {"LEFT", "RIGHT", "FRONT", "BACK"};
const char* MIC_SHORT[NUM_MICS] = {"L", "R", "F", "B"};
const float MIC_GAIN[NUM_MICS]  = {1.00, 0.93, 1.20, 0.95};      // te same co w AUTKO_SOUND

// ===== USTAWIENIA =====
const unsigned long WINDOW_MS = 50;        // okno pomiaru (jak w autku)
const float HP_CUTOFF_HZ      = 1000.0;    // filtr: oslabia dzwieki ponizej ~1 kHz
const int   THRESHOLD_RAW     = 450;       // prog bez filtra (SOUND_THRESHOLD w autku)
const int   THRESHOLD_FILT    = 300;       // prog z filtrem
const unsigned long CLAP_MS   = 200;       // tyle po poczatku klasniecia zbieramy szczyty
const unsigned long QUIET_MS  = 600;       // potem przerwa, zeby echo nie bylo nowym klasnieciem
const unsigned long SHOW_MS   = 1500;      // ring pokazuje zwyciezce przez 1,5 s
const unsigned long NOISE_MS  = 5000;      // cisza liczona w blokach po 5 s
const int   CLIP_LOW = 20, CLIP_HIGH = 4075;   // blisko granic ADC = obcinanie
const float LIVE_SMOOTH = 0.15;            // wygladzanie wartosci na zywo
const bool  SERIAL_PLOTTER = false;        // true = glosnosc co 50 ms do Serial Plottera

// ===== SILNIKI: wylaczone na sztywno =====
const int MOTOR_PINS[6] = {20, 14, 13, 21, 12, 9};   // ENA, IN1, IN2, ENB, IN3, IN4

// ===== RING LED (jak w autku) =====
#define RING_PIN    11
#define RING_LEDS   24
#define RING_BRIGHT 40
Adafruit_NeoPixel ring(RING_LEDS, RING_PIN, NEO_GRB + NEO_KHZ800);
// lewo 6 zolty, prawo 18 niebieski, przod 12 zielony, tyl 0 czerwony
const float    RING_POS[NUM_MICS] = {6, 18, 12, 0};
const uint16_t RING_HUE[NUM_MICS] = {10923, 43690, 21845, 0};
const char* RING_MODES[3] = {"OFF", "LISTEN", "BLINK"};
int ringMode = 1;   // 0 = zgaszony, 1 = jak przy zbieraniu w autku, 2 = miganie na bialo jak sygnal

// ===== WIFI =====
const char* ssid = "ESP32_MicTest";
const char* password = "12345678";
WebServer server(80);

// ===== POMIAR – biezace okno =====
int   winMin[NUM_MICS], winMax[NUM_MICS];
float winFMin[NUM_MICS], winFMax[NUM_MICS];
long  winSum[NUM_MICS];
bool  winClip[NUM_MICS];
long  winCount = 0;
unsigned long winStartUs = 0;
float hpPrevX[NUM_MICS], hpY[NUM_MICS];   // filtr gornoprzepustowy 1. rzedu
float hpAlpha = 0.5;                      // przeliczane z faktycznej czestotliwosci probkowania
float sampleRateHz = 0;                   // probki na sekunde na jeden mikrofon

// ===== WYNIK OKNA (z mnoznikami) =====
int   rawLvl[NUM_MICS], filtLvl[NUM_MICS];
int   dcValue[NUM_MICS];
float liveRaw[NUM_MICS], liveFilt[NUM_MICS];
unsigned long clipUntil[NUM_MICS];
bool  useFilter = false;   // false = jak teraz w autku (USE_FILTER = false)

// ===== USTAWIENIA TESTU (wybierane na stronie) =====
int curFrom  = 0;    // z ktorej strony klaszczesz: 0 L, 1 R, 2 F, 3 B
int curSetup = 0;    // 0 = same mikrofony, 1 = z kapsulami
int curDist  = 2;    // odleglosc [m]
const char* SETUP_NAMES[2] = {"bare", "pods"};

// ===== KLASNIECIA =====
struct Clap {
  uint16_t n;
  uint8_t  setup, dist, from, clip;   // clip: bit i = mikrofon i obcinal
  int8_t   rawWin, filtWin;           // -1 = nikt nie przekroczyl progu
  uint16_t raw[NUM_MICS], filt[NUM_MICS];
};
const int LOG_MAX = 200;
Clap logBuf[LOG_MAX];
int      logCount = 0;
uint16_t nextN = 1;
uint32_t logVersion = 0;   // rosnie przy kazdej zmianie listy (strona wtedy ja pobiera)
const char* LOG_FILE = "/mictest_v2.bin";   // kopia listy we flashu
bool fsOk = false;

bool clapActive = false;
unsigned long clapStart = 0, quietUntil = 0, showUntil = 0;
int  clapRaw[NUM_MICS], clapFilt[NUM_MICS];
uint8_t clapClip = 0;
int  showWin = -1;

// ===== CISZA (bloki po 5 s) =====
// q... = tylko okna bez klasniec (kafelki na stronie)
long qSumR[NUM_MICS], qSumF[NUM_MICS];
int  qMaxR[NUM_MICS], qMaxF[NUM_MICS];
long qCount = 0;
// a... = wszystkie okna (test ringu: w ciszy kazde "klasniecie" to zaklocenie)
long aSum[NUM_MICS];
int  aMax[NUM_MICS];
long aCount = 0;
int  blockClaps = 0;
unsigned long nStart = 0;
int  noiseAvgR[NUM_MICS], noiseMaxR[NUM_MICS], noiseAvgF[NUM_MICS], noiseMaxF[NUM_MICS];
bool noiseValid = false;
// test ringu: ostatni blok w kazdym trybie + ile klasniec wykryto od wlaczenia trybu
int  ringAvg[3][NUM_MICS], ringMax[3][NUM_MICS], ringClaps[3];
bool ringValid[3] = {false, false, false};

// ------------------------------------------------------------
void stopMotors() {
  for (int k = 0; k < 6; k++) {
    pinMode(MOTOR_PINS[k], OUTPUT);
    digitalWrite(MOTOR_PINS[k], LOW);
  }
}

void resetWindow() {
  for (int i = 0; i < NUM_MICS; i++) {
    winMin[i] = 4095;  winMax[i] = 0;
    winFMin[i] = 1e9;  winFMax[i] = -1e9;
    winSum[i] = 0;     winClip[i] = false;
  }
  winCount = 0;
  winStartUs = micros();
}

void resetNoiseBlock() {
  for (int i = 0; i < NUM_MICS; i++) {
    qSumR[i] = qSumF[i] = 0;
    qMaxR[i] = qMaxF[i] = 0;
    aSum[i] = 0;
    aMax[i] = 0;
  }
  qCount = aCount = 0;
  blockClaps = 0;
  nStart = millis();
}

void sampleOnce() {
  for (int i = 0; i < NUM_MICS; i++) {
    int x = analogRead(MIC_PINS[i]);
    if (x < winMin[i]) winMin[i] = x;
    if (x > winMax[i]) winMax[i] = x;
    winSum[i] += x;
    if (x <= CLIP_LOW || x >= CLIP_HIGH) winClip[i] = true;

    // filtr gornoprzepustowy: y = a * (y_poprz + x - x_poprz)
    hpY[i] = hpAlpha * (hpY[i] + x - hpPrevX[i]);
    hpPrevX[i] = x;
    if (hpY[i] < winFMin[i]) winFMin[i] = hpY[i];
    if (hpY[i] > winFMax[i]) winFMax[i] = hpY[i];
  }
  winCount++;
}

int argMax(const int* v) {
  int b = 0;
  for (int i = 1; i < NUM_MICS; i++) if (v[i] > v[b]) b = i;
  return b;
}

// ===== CSV =====
const char* CSV_HEADER = "n,setup,dist_m,from,rawL,rawR,rawF,rawB,rawWin,filtL,filtR,filtF,filtB,filtWin,clip";

String clapCsv(const Clap& c) {
  String s = String((int)c.n) + "," + SETUP_NAMES[c.setup] + "," + String((int)c.dist) + "," + MIC_NAMES[c.from];
  for (int i = 0; i < NUM_MICS; i++) s += "," + String((int)c.raw[i]);
  s += ",";
  s += (c.rawWin >= 0 ? MIC_NAMES[c.rawWin] : "none");
  for (int i = 0; i < NUM_MICS; i++) s += "," + String((int)c.filt[i]);
  s += ",";
  s += (c.filtWin >= 0 ? MIC_NAMES[c.filtWin] : "none");
  s += ",";
  if (c.clip == 0) s += "-";
  else for (int i = 0; i < NUM_MICS; i++) if (c.clip & (1 << i)) s += MIC_SHORT[i];
  return s;
}

void printCsvHeader() {
  Serial.print("CSV: ");
  Serial.println(CSV_HEADER);
}

// ===== ZAPIS LISTY WE FLASHU (zeby nie znikla po wylaczeniu zasilania) =====
void saveAppend(const Clap& c) {          // po kazdym klasnieciu: dopisanie 1 wpisu
  if (!fsOk) return;
  File f = LittleFS.open(LOG_FILE, FILE_APPEND);
  if (!f) return;
  f.write((const uint8_t*)&c, sizeof(Clap));
  f.close();
}

void saveAll() {                          // po cofnieciu / wyczyszczeniu: plik od nowa
  if (!fsOk) return;
  if (logCount == 0) {
    if (LittleFS.exists(LOG_FILE)) LittleFS.remove(LOG_FILE);
    return;
  }
  File f = LittleFS.open(LOG_FILE, FILE_WRITE);
  if (!f) return;
  f.write((const uint8_t*)logBuf, sizeof(Clap) * logCount);
  f.close();
}

void loadSavedLog() {                     // przy starcie: odczyt (ostatnie LOG_MAX wpisow)
  if (!fsOk || !LittleFS.exists(LOG_FILE)) return;
  File f = LittleFS.open(LOG_FILE, FILE_READ);
  if (!f) return;
  size_t total = f.size() / sizeof(Clap);
  size_t skip = total > (size_t)LOG_MAX ? total - LOG_MAX : 0;
  f.seek(skip * sizeof(Clap));
  logCount = 0;
  while (logCount < LOG_MAX && f.read((uint8_t*)&logBuf[logCount], sizeof(Clap)) == sizeof(Clap)) logCount++;
  f.close();
  if (logCount > 0) nextN = logBuf[logCount - 1].n + 1;
  logVersion++;
}

// ===== KLASNIECIE: koniec zbierania szczytow =====
void finishClap() {
  clapActive = false;
  quietUntil = millis() + QUIET_MS;
  ringClaps[ringMode]++;
  blockClaps++;

  // Test ringu (OFF / BLINK): dzwiek ponad progiem tylko liczymy, nie trafia do listy klasniec
  if (ringMode != 1) {
    Serial.printf("RINGTEST ring=%s: sound over threshold, not saved (L %d R %d F %d B %d)\n",
                  RING_MODES[ringMode], clapRaw[0], clapRaw[1], clapRaw[2], clapRaw[3]);
    return;
  }

  Clap c;
  c.n = nextN++;
  c.setup = curSetup;  c.dist = curDist;  c.from = curFrom;  c.clip = clapClip;
  for (int i = 0; i < NUM_MICS; i++) {
    c.raw[i]  = (uint16_t)clapRaw[i];
    c.filt[i] = (uint16_t)clapFilt[i];
  }
  int rw = argMax(clapRaw), fw = argMax(clapFilt);
  c.rawWin  = clapRaw[rw]  >= THRESHOLD_RAW  ? rw : -1;
  c.filtWin = clapFilt[fw] >= THRESHOLD_FILT ? fw : -1;

  bool full = (logCount == LOG_MAX);
  if (full) {                         // pelno: najstarsze wypada
    memmove(logBuf, logBuf + 1, sizeof(Clap) * (LOG_MAX - 1));
    logCount--;
  }
  logBuf[logCount++] = c;
  logVersion++;
  if (full) saveAll(); else saveAppend(c);

  showWin = useFilter ? c.filtWin : c.rawWin;   // ring: zwyciezca w wybranym trybie
  showUntil = millis() + SHOW_MS;

  Serial.print("CLAP,");
  Serial.println(clapCsv(c));
}

// Wykrywanie klasniecia: start, gdy ktorys mikrofon przekroczy prog,
// potem przez CLAP_MS zbieramy najwyzszy szczyt kazdego mikrofonu
void detectClap(int maxR, int maxF) {
  unsigned long now = millis();
  if (clapActive) {
    for (int i = 0; i < NUM_MICS; i++) {
      if (rawLvl[i]  > clapRaw[i])  clapRaw[i]  = rawLvl[i];
      if (filtLvl[i] > clapFilt[i]) clapFilt[i] = filtLvl[i];
      if (winClip[i]) clapClip |= (1 << i);
    }
    if (now - clapStart >= CLAP_MS) finishClap();
    return;
  }
  if (now < quietUntil) return;
  bool over = useFilter ? (maxF >= THRESHOLD_FILT) : (maxR >= THRESHOLD_RAW);
  if (!over) return;

  clapActive = true;
  clapStart = now;
  clapClip = 0;
  for (int i = 0; i < NUM_MICS; i++) {
    clapRaw[i]  = rawLvl[i];
    clapFilt[i] = filtLvl[i];
    if (winClip[i]) clapClip |= (1 << i);
  }
}

// Cisza: srednia i maksimum w blokach po 5 s
void updateNoise() {
  unsigned long now = millis();
  for (int i = 0; i < NUM_MICS; i++) {          // wszystkie okna (test ringu)
    aSum[i] += rawLvl[i];
    if (rawLvl[i] > aMax[i]) aMax[i] = rawLvl[i];
  }
  aCount++;
  if (!clapActive && now >= quietUntil) {       // tylko okna bez klasniec (kafelki)
    for (int i = 0; i < NUM_MICS; i++) {
      qSumR[i] += rawLvl[i];
      qSumF[i] += filtLvl[i];
      if (rawLvl[i]  > qMaxR[i]) qMaxR[i] = rawLvl[i];
      if (filtLvl[i] > qMaxF[i]) qMaxF[i] = filtLvl[i];
    }
    qCount++;
  }
  if (now - nStart < NOISE_MS) return;

  if (qCount >= 20) {   // co najmniej 1 s cichych okien w bloku
    for (int i = 0; i < NUM_MICS; i++) {
      noiseAvgR[i] = qSumR[i] / qCount;   noiseMaxR[i] = qMaxR[i];
      noiseAvgF[i] = qSumF[i] / qCount;   noiseMaxF[i] = qMaxF[i];
    }
    noiseValid = true;
  }
  if (aCount > 0) {
    for (int i = 0; i < NUM_MICS; i++) {
      ringAvg[ringMode][i] = aSum[i] / aCount;
      ringMax[ringMode][i] = aMax[i];
    }
    ringValid[ringMode] = true;
    Serial.printf("NOISE ring=%s filter=%s | avg L:%d R:%d F:%d B:%d | max L:%d R:%d F:%d B:%d | claps %d | dc %d %d %d %d | fs %d Hz\n",
                  RING_MODES[ringMode], useFilter ? "ON" : "OFF",
                  ringAvg[ringMode][0], ringAvg[ringMode][1], ringAvg[ringMode][2], ringAvg[ringMode][3],
                  ringMax[ringMode][0], ringMax[ringMode][1], ringMax[ringMode][2], ringMax[ringMode][3],
                  blockClaps, dcValue[0], dcValue[1], dcValue[2], dcValue[3], (int)sampleRateHz);
  }
  resetNoiseBlock();
}

// Koniec okna 50 ms: glosnosc kazdego mikrofonu (jak w autku) i dalej wykrywanie klasniec
void finishWindow() {
  if (winCount == 0) return;
  float dt = (micros() - winStartUs) / 1e6;
  if (dt > 0) {
    sampleRateHz = winCount / dt;
    float rc  = 1.0 / (2.0 * PI * HP_CUTOFF_HZ);
    float dts = 1.0 / sampleRateHz;
    hpAlpha = rc / (rc + dts);
  }

  int maxR = 0, maxF = 0;
  for (int i = 0; i < NUM_MICS; i++) {
    dcValue[i] = winSum[i] / winCount;
    rawLvl[i]  = (int)((winMax[i] - winMin[i]) * MIC_GAIN[i]);
    filtLvl[i] = (int)((winFMax[i] - winFMin[i]) * MIC_GAIN[i]);
    liveRaw[i]  += LIVE_SMOOTH * (rawLvl[i]  - liveRaw[i]);
    liveFilt[i] += LIVE_SMOOTH * (filtLvl[i] - liveFilt[i]);
    if (winClip[i]) clipUntil[i] = millis() + 1000;   // CLIP widoczny przez 1 s
    if (rawLvl[i]  > maxR) maxR = rawLvl[i];
    if (filtLvl[i] > maxF) maxF = filtLvl[i];
  }

  if (SERIAL_PLOTTER) {
    const int* v = useFilter ? filtLvl : rawLvl;
    Serial.printf("LEFT:%d,RIGHT:%d,FRONT:%d,BACK:%d\n", v[0], v[1], v[2], v[3]);
  }

  detectClap(maxR, maxF);
  updateNoise();
}

// ===== RING =====
void drawPoint(float pos, uint16_t hue) {
  for (int i = 0; i < RING_LEDS; i++) {
    float d = fabs(i - pos);
    if (d > RING_LEDS / 2) d = RING_LEDS - d;   // odleglosc po okregu
    float b = 1.0 - d / 2.0;
    if (b < 0) b = 0;
    ring.setPixelColor(i, ring.ColorHSV(hue, 255, (uint8_t)(255 * b)));
  }
}

// "slucham": slaby bialy punkt z ogonem kreci sie dookola (jak w autku)
void drawListening() {
  float pos = fmod(millis() / 60.0, RING_LEDS);
  for (int i = 0; i < RING_LEDS; i++) {
    float d = pos - i;
    if (d < 0) d += RING_LEDS;
    float b = 1.0 - d / 5.0;
    if (b < 0) b = 0;
    uint8_t v = 60 * b;
    ring.setPixelColor(i, v, v, v);
  }
}

void updateRing() {
  static int drawnMode = -1;
  static unsigned long lastDraw = 0;
  if (ringMode == 0) {                       // OFF: zgaszony, bez wysylania danych
    if (drawnMode != 0) { ring.clear(); ring.show(); drawnMode = 0; }
    return;
  }
  if (millis() - lastDraw < 20) return;      // co 20 ms, jak w autku
  lastDraw = millis();
  drawnMode = ringMode;

  if (ringMode == 2) {                       // BLINK: caly ring na bialo co 250 ms (jak sygnal)
    uint8_t v = ((millis() / 250) % 2 == 0) ? 255 : 0;
    for (int i = 0; i < RING_LEDS; i++) ring.setPixelColor(i, v, v, v);
  } else if (millis() < showUntil && showWin >= 0) {
    drawPoint(RING_POS[showWin], RING_HUE[showWin]);
  } else {
    drawListening();
  }
  ring.show();
}

// ===== STRONA WWW =====
const char PAGE[] PROGMEM = R"rawliteral(<!DOCTYPE html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>MIC TEST v2</title>
<style>
*{box-sizing:border-box}
body{margin:0;padding:12px;background:#101114;color:#eceff4;font:15px/1.4 -apple-system,system-ui,Arial,sans-serif}
h1{font-size:19px;margin:0 0 2px}
h2{font-size:15px;margin:0 0 6px}
.mut{color:#9aa3b2;font-size:13px}
.card{background:#1b1d22;border-radius:12px;padding:12px;margin:10px 0}
.seg{display:flex;gap:6px;margin:8px 0}
.seg button{flex:1;min-width:0;padding:10px 4px;border:1px solid #2a2d34;border-radius:9px;background:#23262d;color:#eceff4;font-size:15px}
.seg button.on{background:#eceff4;color:#111;border-color:#eceff4;font-weight:600}
.sides button{font-weight:700;padding:12px 2px;opacity:.45;border:0;font-size:14px}
.sides button.on{opacity:1;box-shadow:0 0 0 3px #fff inset}
.sides span{font-weight:400;font-size:13px}
#status{font-size:21px;font-weight:700}
#last{margin-top:4px}
table{width:100%;border-collapse:collapse;font-size:13px;margin-top:6px}
th,td{padding:5px 3px;border-bottom:1px solid #2a2d34;text-align:right;white-space:nowrap}
th{color:#9aa3b2;font-weight:400}
th:first-child,td:first-child{text-align:left}
tr.cur td{background:#23262d}
.mics{display:grid;grid-template-columns:1fr 1fr;gap:8px}
.tile{background:#23262d;border-radius:10px;padding:8px}
.big{font-size:22px;font-weight:700}
.bar{height:8px;background:#33363d;border-radius:4px;overflow:hidden;margin:4px 0}
.fill{height:100%;width:0}
.clip{color:#fff;background:#ef4444;border-radius:5px;padding:0 5px;font-size:12px;display:none}
.act{display:flex;gap:6px;margin-top:8px}
.act button{flex:1;padding:10px;border:0;border-radius:9px;background:#2b2f37;color:#eceff4;font-size:14px}
textarea{width:100%;height:120px;margin-top:8px;background:#0b0c0e;color:#cfd6e4;border:1px solid #2a2d34;border-radius:8px;font:16px/1.3 ui-monospace,Menlo,monospace;padding:8px}
</style></head><body>
<h1>MIC TEST v2</h1>
<div class="mut" id="info">connecting...</div>

<div class="card">
 <div id="status">...</div>
 <div class="mut" id="last">No claps yet</div>
</div>

<div class="card">
 <h2>Direction test</h2>
 <div class="mut">Pick where you stand, then clap 10 times, about every 3 s (wait for the ring colour). Ring must be on LISTEN.</div>
 <div class="seg" id="setupSeg"><button data-v="0">Bare mics</button><button data-v="1">With pods</button></div>
 <div class="seg" id="distSeg"><button data-v="1">1 m</button><button data-v="2">2 m</button><button data-v="3">3 m</button></div>
 <div class="seg sides" id="fromSeg"></div>
 <table id="res"></table>
 <div class="mut" id="miss"></div>
 <div class="mut">gap = how much louder the facing mic is than the opposite one · own = mean peak of the facing mic</div>
 <div class="act"><button id="undo">Undo last clap</button><button id="clear">Clear all</button></div>
</div>

<div class="card">
 <h2>Microphones</h2>
 <div class="mics" id="mics"></div>
 <div class="seg" id="filterSeg"><button data-v="0">Raw (as the car now)</button><button data-v="1">Filter 1 kHz</button></div>
</div>

<div class="card">
 <h2>Ring test</h2>
 <div class="mut">Stay quiet. OFF → LISTEN → BLINK, about 15 s each. "claps" counts from switching the mode on and should stay 0.</div>
 <div class="seg" id="ringSeg"><button data-v="0">OFF</button><button data-v="1">LISTEN</button><button data-v="2">BLINK</button></div>
 <table id="rt"></table>
</div>

<div class="card">
 <h2>Data</h2>
 <div class="act"><button id="copy">Copy CSV</button></div>
 <div class="mut" id="copymsg">Paste it into the chat with Claude (or send a screenshot of the tables).</div>
 <div class="mut" id="savemsg"></div>
 <textarea id="csv" spellcheck="false"></textarea>
</div>

<script>
const N=['LEFT','RIGHT','FRONT','BACK'];
const COL=['#facc15','#3b82f6','#22c55e','#ef4444'], TXT=['#111','#fff','#111','#fff'];
const RM=['OFF','LISTEN','BLINK'];
const $=id=>document.getElementById(id);
let D=null, ver=-1, claps=[], busy=false;

$('fromSeg').innerHTML=N.map((n,i)=>`<button data-v="${i}" style="background:${COL[i]};color:${TXT[i]}">${n}<br><span id="cnt${i}">0</span></button>`).join('');
$('mics').innerHTML=N.map((n,i)=>`<div class="tile"><b>${n}</b> <span class="clip" id="clip${i}">CLIP</span>
 <div class="big" id="lv${i}">0</div><div class="bar"><div class="fill" id="bar${i}" style="background:${COL[i]}"></div></div>
 <div class="mut" id="det${i}"></div></div>`).join('');

function seg(id,key){
 $(id).addEventListener('click',e=>{
  const b=e.target.closest('button'); if(!b) return;
  const v=+b.dataset.v;
  if(D){ D[key]=v; render(); }
  fetch('/set?'+key+'='+v).then(poll).catch(()=>{});
 });
}
seg('setupSeg','setup'); seg('distSeg','dist'); seg('fromSeg','from'); seg('filterSeg','filter'); seg('ringSeg','ring');

function mark(id,v){ Array.from($(id).children).forEach(b=>b.classList.toggle('on',+b.dataset.v===v)); }
function pc(h,n){ return n?Math.round(h/n*100)+'%':'-'; }
function db(x){ return (x>=0?'+':'')+x.toFixed(1); }
function gap(v,i){ return 20*Math.log10(Math.max(v[i],1)/Math.max(v[i^1],1)); }

function render(){
 if(!D) return;
 $('info').textContent=`${D.fs} Hz per mic · ${D.filter?'FILTER 1 kHz':'RAW'} · threshold ${D.filter?D.thf:D.thr} · ring ${RM[D.ring]}`;
 mark('setupSeg',D.setup); mark('distSeg',D.dist); mark('fromSeg',D.from); mark('filterSeg',D.filter); mark('ringSeg',D.ring);

 const st=$('status');
 if(D.ring!==1){ st.textContent='RING TEST · claps are not saved'; st.style.color='#fb923c'; }
 else if(D.state==='ready'){ st.textContent='READY · clap from '+N[D.from]; st.style.color='#22c55e'; }
 else if(D.state==='clap'){ st.textContent='CLAP...'; st.style.color='#facc15'; }
 else { st.textContent='wait...'; st.style.color='#9aa3b2'; }

 if(D.last){
  const L=D.last, w=D.filter?L.fw:L.rw, ok=(w===L.from);
  $('last').innerHTML=`#${L.n} from <b>${N[L.from]}</b> → won <b style="color:${w>=0?COL[w]:'#999'}">${w>=0?N[w]:'none'}</b> ${ok?'✓':'✗'} &nbsp;·&nbsp; L ${L.r[0]} R ${L.r[1]} F ${L.r[2]} B ${L.r[3]}`;
 } else $('last').textContent='No claps yet';

 for(let i=0;i<4;i++){
  const v=D.filter?D.lf[i]:D.lv[i];
  $('lv'+i).textContent=v;
  $('bar'+i).style.width=Math.min(100,v/2000*100)+'%';
  const a=D.filter?D.nfa:D.na, m=D.filter?D.nfm:D.nm;
  $('det'+i).textContent=`DC ${D.dc[i]} · silence `+(D.nv?`${a[i]} / max ${m[i]}`:'measuring...');
  $('clip'+i).style.display=D.clip[i]?'inline':'none';
 }

 let h='<tr><th>Ring</th><th>silence L/R/F/B</th><th>max L/R/F/B</th><th>claps</th></tr>';
 for(let k=0;k<3;k++){
  const r=D.rt[k];
  h+=`<tr${k===D.ring?' class="cur"':''}><td>${RM[k]}</td>`+(r[0]
   ?`<td>${r.slice(1,5).join('/')}</td><td>${r.slice(5,9).join('/')}</td><td>${r[9]}</td>`
   :`<td colspan="3" class="mut">${k===D.ring?'measuring... (5 s)':'-'}</td>`)+'</tr>';
 }
 $('rt').innerHTML=h;
 $('savemsg').textContent=D.saved?`${D.n} claps saved in the ESP32 flash (they survive a power-off).`:'Not saved in flash: copy the CSV before switching off!';
 $('savemsg').style.color=D.saved?'#9aa3b2':'#fb923c';
 renderResults();
}

function renderResults(){
 if(!D) return;
 const su=D.setup?'pods':'bare';
 const sel=claps.filter(c=>c.setup===su&&c.dist===D.dist);
 let h=`<tr><th>${su}, ${D.dist} m</th><th>n</th><th>hit raw</th><th>hit filt</th><th>gap dB</th><th>own</th></tr>`;
 let T={n:0,hr:0,hf:0,g:0}, miss={};
 for(let i=0;i<4;i++){
  const L=sel.filter(c=>c.from===N[i]), n=L.length;
  const hr=L.filter(c=>c.rw===N[i]).length, hf=L.filter(c=>c.fw===N[i]).length;
  const g=L.reduce((a,c)=>a+gap(c.r,i),0), own=L.reduce((a,c)=>a+c.r[i],0);
  L.forEach(c=>{ if(c.rw!==N[i]){ const k=N[i]+'→'+c.rw; miss[k]=(miss[k]||0)+1; } });
  T.n+=n; T.hr+=hr; T.hf+=hf; T.g+=g;
  $('cnt'+i).textContent=n;
  h+=`<tr><td style="color:${COL[i]}">${N[i]}</td><td>${n}</td><td>${pc(hr,n)}</td><td>${pc(hf,n)}</td><td>${n?db(g/n):'-'}</td><td>${n?Math.round(own/n):'-'}</td></tr>`;
 }
 h+=`<tr><td><b>ALL</b></td><td>${T.n}</td><td>${pc(T.hr,T.n)}</td><td>${pc(T.hf,T.n)}</td><td>${T.n?db(T.g/T.n):'-'}</td><td></td></tr>`;
 $('res').innerHTML=h;
 const ks=Object.keys(miss);
 $('miss').textContent=ks.length?'Misses (raw): '+ks.map(k=>k+' '+miss[k]).join(', '):'';
}

function parse(t){
 return t.split('\n').filter(l=>/^\d/.test(l)).map(l=>{ const a=l.split(',');
  return {n:+a[0],setup:a[1],dist:+a[2],from:a[3],r:[+a[4],+a[5],+a[6],+a[7]],rw:a[8],f:[+a[9],+a[10],+a[11],+a[12]],fw:a[13],clip:a[14]}; });
}
function loadLog(){
 fetch('/log',{cache:'no-store'}).then(r=>r.text()).then(t=>{ $('csv').value=t; claps=parse(t); renderResults(); }).catch(()=>{ ver=-1; });
}
function poll(){
 if(busy) return; busy=true;
 fetch('/data',{cache:'no-store'}).then(r=>r.json()).then(d=>{
  D=d; if(d.ver!==ver){ ver=d.ver; loadLog(); } render();
 }).catch(()=>{ $('info').textContent='no connection: is the phone on the ESP32_MicTest WiFi?'; })
 .then(()=>{ busy=false; });
}

$('undo').onclick=()=>fetch('/undo').then(poll);
$('clear').onclick=()=>{ if(confirm('Clear ALL claps (every setup and distance)?')) fetch('/clear').then(poll); };
$('copy').onclick=()=>{
 const t=$('csv'); let ok=false;
 try{ t.focus(); t.select(); t.setSelectionRange(0,t.value.length); ok=document.execCommand('copy'); }catch(e){}
 if(!ok&&navigator.clipboard&&window.isSecureContext){ navigator.clipboard.writeText(t.value).then(()=>{ $('copymsg').textContent='Copied.'; }).catch(()=>{}); }
 t.blur();
 $('copymsg').textContent=ok?'Copied. Paste it into the chat with Claude.':'Tap the text, Select All, Copy.';
};
setInterval(poll,250); poll();
</script></body></html>)rawliteral";

void addArr(String& j, const char* key, const int* v) {
  j += ",\""; j += key; j += "\":[";
  for (int i = 0; i < NUM_MICS; i++) {
    if (i) j += ",";
    j += String(v[i]);
  }
  j += "]";
}

void handleData() {
  unsigned long now = millis();
  const char* state = clapActive ? "clap" : (now < quietUntil ? "wait" : "ready");
  int lv[NUM_MICS], lf[NUM_MICS], clip[NUM_MICS];
  for (int i = 0; i < NUM_MICS; i++) {
    lv[i] = (int)liveRaw[i];
    lf[i] = (int)liveFilt[i];
    clip[i] = now < clipUntil[i] ? 1 : 0;
  }

  String j = "{\"fs\":" + String((int)sampleRateHz);
  j += ",\"filter\":" + String(useFilter ? 1 : 0);
  j += ",\"ring\":" + String(ringMode);
  j += ",\"from\":" + String(curFrom);
  j += ",\"setup\":" + String(curSetup);
  j += ",\"dist\":" + String(curDist);
  j += ",\"thr\":" + String(THRESHOLD_RAW);
  j += ",\"thf\":" + String(THRESHOLD_FILT);
  j += ",\"ver\":" + String((unsigned long)logVersion);
  j += ",\"n\":" + String(logCount);
  j += ",\"saved\":" + String(fsOk ? 1 : 0);
  j += ",\"state\":\"";  j += state;  j += "\"";
  addArr(j, "lv", lv);
  addArr(j, "lf", lf);
  addArr(j, "dc", dcValue);
  addArr(j, "clip", clip);
  j += ",\"nv\":" + String(noiseValid ? 1 : 0);
  addArr(j, "na", noiseAvgR);
  addArr(j, "nm", noiseMaxR);
  addArr(j, "nfa", noiseAvgF);
  addArr(j, "nfm", noiseMaxF);

  j += ",\"rt\":[";
  for (int m = 0; m < 3; m++) {
    if (m) j += ",";
    j += "[" + String(ringValid[m] ? 1 : 0);
    for (int i = 0; i < NUM_MICS; i++) j += "," + String(ringAvg[m][i]);
    for (int i = 0; i < NUM_MICS; i++) j += "," + String(ringMax[m][i]);
    j += "," + String(ringClaps[m]) + "]";
  }
  j += "]";

  if (logCount > 0) {
    const Clap& c = logBuf[logCount - 1];
    j += ",\"last\":{\"n\":" + String((int)c.n);
    j += ",\"from\":" + String((int)c.from);
    j += ",\"rw\":" + String((int)c.rawWin);
    j += ",\"fw\":" + String((int)c.filtWin);
    int r[NUM_MICS], f[NUM_MICS];
    for (int i = 0; i < NUM_MICS; i++) { r[i] = c.raw[i]; f[i] = c.filt[i]; }
    addArr(j, "r", r);
    addArr(j, "f", f);
    j += "}";
  } else {
    j += ",\"last\":null";
  }
  j += "}";
  server.send(200, "application/json", j);
}

void handleLog() {
  String s = "# MIC TEST v2 · gain L/R/F/B 1.00/0.93/1.20/0.95 · threshold raw " + String(THRESHOLD_RAW) +
             " / filter " + String(THRESHOLD_FILT) + " · " + String((int)sampleRateHz) + " Hz per mic\n";
  s += CSV_HEADER;
  s += "\n";
  for (int k = 0; k < logCount; k++) {
    s += clapCsv(logBuf[k]);
    s += "\n";
  }
  server.send(200, "text/plain", s);
}

void handleSet() {
  if (server.hasArg("from"))   { int v = server.arg("from").toInt();  if (v >= 0 && v < NUM_MICS) curFrom = v; }
  if (server.hasArg("setup"))  { int v = server.arg("setup").toInt(); if (v == 0 || v == 1) curSetup = v; }
  if (server.hasArg("dist"))   { int v = server.arg("dist").toInt();  if (v >= 1 && v <= 5) curDist = v; }
  if (server.hasArg("filter")) { useFilter = server.arg("filter").toInt() == 1; }
  if (server.hasArg("ring")) {
    int v = server.arg("ring").toInt();
    if (v >= 0 && v <= 2 && v != ringMode) {
      ringMode = v;
      ringClaps[v] = 0;       // licznik od nowa dla tego trybu
      resetNoiseBlock();      // blok ciszy liczony od nowa, juz w nowym trybie
    }
  }
  server.send(200, "text/plain", "ok");
}

// ------------------------------------------------------------
void setup() {
  stopMotors();                 // najpierw: silniki na pewno stoja
  Serial.begin(115200);
  analogReadResolution(12);

  ring.begin();
  ring.setBrightness(RING_BRIGHT);
  ring.clear();
  ring.show();

  for (int i = 0; i < NUM_MICS; i++) {
    hpPrevX[i] = analogRead(MIC_PINS[i]);
    hpY[i] = 0;
    liveRaw[i] = liveFilt[i] = 0;
    clipUntil[i] = 0;
  }
  resetWindow();
  resetNoiseBlock();

  fsOk = LittleFS.begin(true);   // true = przy pierwszym uruchomieniu sformatuj (kilka sekund)
  loadSavedLog();

  WiFi.softAP(ssid, password);
  server.on("/", []() { server.send_P(200, "text/html", PAGE); });
  server.on("/data", handleData);
  server.on("/log", handleLog);
  server.on("/set", handleSet);
  server.on("/undo", []() {
    if (logCount > 0) {
      nextN = logBuf[logCount - 1].n;
      logCount--;
      logVersion++;
      saveAll();
      Serial.println("UNDO last clap");
    }
    server.send(200, "text/plain", "ok");
  });
  server.on("/clear", []() {
    logCount = 0;
    nextN = 1;
    logVersion++;
    saveAll();
    Serial.println("CLEAR all claps");
    printCsvHeader();
    server.send(200, "text/plain", "ok");
  });
  server.begin();

  Serial.println("MIC TEST v2 ready. WiFi: ESP32_MicTest / 12345678, page: 192.168.4.1");
  if (!fsOk) Serial.println("Flash memory not available: claps are kept only until power off");
  else Serial.printf("Saved claps in flash: %d\n", logCount);
  printCsvHeader();
  for (int k = 0; k < logCount; k++) {      // zapisane wczesniej klasniecia tez na Serial
    Serial.print("CLAP,");
    Serial.println(clapCsv(logBuf[k]));
  }
}

void loop() {
  for (int k = 0; k < 16; k++) sampleOnce();      // seria probek (jak w autku)

  if (micros() - winStartUs >= WINDOW_MS * 1000UL) {
    finishWindow();
    resetWindow();
  }

  server.handleClient();
  updateRing();
}
