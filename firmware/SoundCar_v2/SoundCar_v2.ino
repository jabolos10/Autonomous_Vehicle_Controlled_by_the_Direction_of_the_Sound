#include <Adafruit_NeoPixel.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>   // ustawienia jazdy zapisane w pamieci ESP32 (strona /settings)

#define LED_PIN 38
#define MIC_PIN_1 1      // left mic GPIO1
#define MIC_PIN_2 2      // right mic GPIO2
#define MIC_PIN_3 4      // front mic GPIO4 (ADC1_3)
#define MIC_PIN_4 10     // back mic GPIO10 (ADC1_9)

// Pins for L298N
int ENA = 20;
int IN1 = 14;
int IN2 = 13;
int ENB = 21;
int IN3 = 12;
int IN4 = 9;

Adafruit_NeoPixel strip(1, LED_PIN, NEO_GRB + NEO_KHZ800);
WebServer server(80);

// ===== LED RING (WS2812B, 24 diody) =====
#define RING_PIN     11          // DI ringu (zmienione z 47)
#define RING_LEDS    24
#define RING_BRIGHT  40          // max 255; przy zasilaniu z USB trzymaj nisko
const bool RING_ENABLED = true;  // false = ring calkiem zgaszony (test: czy ring zakloca mikrofony)
Adafruit_NeoPixel ring(RING_LEDS, RING_PIN, NEO_GRB + NEO_KHZ800);

// Uklad diod na autku: 0 = tyl, 6 = lewo, 12 = przod, 18 = prawo
const float RING_BACK  = 0;
const float RING_LEFT  = 6;
const float RING_FRONT = 12;
const float RING_RIGHT = 18;

// Kolory (HSV)
const uint16_t HUE_LEFT  = 10923;   // zolty
const uint16_t HUE_FRONT = 21845;   // zielony
const uint16_t HUE_RIGHT = 43690;   // niebieski
const uint16_t HUE_BACK  = 0;       // czerwony

const unsigned long TURN_DURATION = 750;  // przyblizony czas obrotu [ms] – tylko do animacji ringu/strony i gdy USE_ENCODERS = false

// ===== ENKODERY + JAZDA (28.11) =====
// Kanal A enkodera: lewy silnik -> GPIO 5, prawy -> GPIO 6 (VCC enkoderow 3,3 V).
// ENC_TEST 28.11: 500 impulsow na obrot kola; na 255 PWM prawy kreci ok. 3 % szybciej (kola w powietrzu);
// obrot 750 ms na 255 NA PODLODZE = ok. 290-350 impulsow na kolo = ok. 110 st.  -> ok. 2,8 impulsu na stopien.
const bool USE_ENCODERS = true;       // false = stara jazda na czas, pelna moc
#define ENC_L_PIN 5
#define ENC_R_PIN 6
const uint32_t PWM_FREQ = 300;       // czestotliwosc PWM silnikow [Hz]. ENC_TEST 28.11: 300 Hz najplynniej i ok. 20 % szybciej niz 1 kHz;
                                     // 5 kHz ledwo rusza, 10 kHz stoi (L298N za wolny)
// ----- USTAWIENIA JAZDY: domyslne wartosci. Zmieniasz je na stronie http://192.168.4.1/settings (bez wgrywania),
//       zapisuja sie w pamieci ESP32 i zostaja po wylaczeniu. "Reset to defaults" wraca do tych liczb.
const int  DRIVE_PWM_DEF = 210;       // moc jazdy prosto (0-255). 28.11: 170 bylo za wolno ("meczy sie")
const int  TURN_PWM_DEF  = 210;       // moc obrotu w miejscu
const long TURN_PULSES_90_DEF = 258;  // impulsy na kolo: obrot w PRAWO o 90 st. (kalibracja na podlodze 01.12; 28.11: 255)
const long TURN_PULSES_R180_DEF = 570;  // w prawo o 180 st. (01.12; 2 x 255 = 510 dawalo tylko ok. 150 st.)
const long TURN_PULSES_L90_DEF  = 247;  // w lewo o 90 st. (01.12; lewo obraca sie latwiej niz prawo)
const long TURN_PULSES_L180_DEF = 563;  // w lewo o 180 st. (01.12)
const long DRIVE_PULSES_DEF = 1000;   // dystans jazdy prosto: 500 imp. = 1 obrot kola, 1000 = ok. 40 cm
const bool TURN_BALANCE_DEF = true;   // w obrocie dopala wolniejsze kolo
int  drivePwm = DRIVE_PWM_DEF, turnPwm = TURN_PWM_DEF;
long turnPulses90 = TURN_PULSES_90_DEF, drivePulses = DRIVE_PULSES_DEF;   // turnPulses90 = obrot w PRAWO o 90 st.
// 01.12: jazda z katem pokazala, ze duze obroty (np. 180 st.) wychodza za krotkie, a w lewo inaczej niz w prawo,
// wiec kazda strona ma dwa punkty kalibracji: 90 i 180 st. (miedzy nimi linia prosta, ponizej 90 st. proporcjonalnie)
long turnPulsesL90 = TURN_PULSES_L90_DEF, turnPulsesR180 = TURN_PULSES_R180_DEF, turnPulsesL180 = TURN_PULSES_L180_DEF;
bool testTurnOnly = false;   // test obrotu z /settings: po obrocie bez jazdy prosto
bool turnBalance = TURN_BALANCE_DEF;
bool toneMode = false;                // false = klaskanie, true = ton (przelacznik "Listen for" na stronie, zapis w pamieci)
bool phaseMode = false;               // true (razem z toneMode) = ton 440 Hz: kat z roznicy faz i obrot o dokladny kat (30.11)
bool stayMode = false;                // true = autko stoi w miejscu: slucha, decyduje i pokazuje kierunek na ringu, ale nie jedzie (01.12)
const unsigned long STAY_SHOW_MS = 2500;
// tryb "Follow live" (01.12, do filmiku): auto slucha bez konca i nie jedzie; sumy dopasowania tonu powoli "zapominaja"
// (co 50 ms x 0.93, czyli pamiec ok. 0,7 s), wiec kat na ringu i na stronie na biezaco idzie za przesuwanym glosnikiem
bool trackMode = false;                // nie zapisywany: po wlaczeniu zasilania auto zawsze startuje normalnie
const float TRACK_DECAY = 0.93f;
float liveAngF = -1, liveMx = 0;      // 07.12: kat na zywo po filtrze skokow (-1 = brak) i najwieksza amplituda tonu
float lfCand = -1; int lfCnt = 0; unsigned long lfLastOk = 0;
const unsigned long TRACK_LOG_MS = 1000;
// tryb "Chase" (01.12): Follow live + jazda za dzwiekiem. Co 100 ms kat z fazy 440 Hz (pamiec ok. 0,4 s):
// |kat| <= 60 st. -> jedzie do przodu i skreca plynnie (rozne predkosci kol), > 60 st. -> obraca sie w miejscu,
// tonu nie slychac albo jest bardzo glosny (blisko zrodla) -> stoi
bool chaseMode = false;
// wszystkie parametry poscigu da sie zmieniac w /settings (zapis w pamieci), bez ponownego wgrywania
int   chaseMemMs  = 400;               // pamiec kata [ms]: krotsza = szybciej reaguje, dluzsza = spokojniej
float chaseGain   = 2.0f;              // PWM na stopien kata: 30 st. -> roznica kol 60
int   chaseBase   = 210;               // predkosc jazdy w poscigu (PWM)
float chaseSpinDeg = 45.0f;            // powyzej tego kata obrot w miejscu
float chaseDecayFromMem() { return expf(-50.0f / max(chaseMemMs, 100)); }   // mnoznik co 50 ms
float chaseStopAmp = 20.0f;            // amplituda tonu, przy ktorej auto uznaje, ze jest przy zrodle (ustawiane w /settings, zapisywane)
// 01.12 po pierwszej probie: blisko telefonu amplituda 15-25 (przy samym telefonie 50-95), w ciszy z krotka pamiecia
// zdarzalo sie 3-5 -> auto "wymyslalo" kierunek. Dlatego: rusza dopiero od 6 (2 odczyty z rzedu), a przy zrodle
// staje i stoi, dopoki ton nie spadnie ponizej 60 % progu (histereza, zeby nie szarpal tam i z powrotem)
float chaseMinAmp = 6.0f;              // od tej amplitudy auto rusza   // co tyle ms kat trafia do tabeli Decisions (direction = "track")   // tyle trwa faza ruchu w trybie "stoi" (ring pokazuje kierunek dzwieku)
float lastAngle = -1, lastTurn = 0, lastDRL = 0, lastDFB = 0;   // tryb 440 Hz: ostatni kat dzwieku [st.], obrot (+ prawo, - lewo), roznice faz
// Koncowka ruchu zawsze tym samym tempem, zeby kat i dystans nie zalezaly od ustawionej mocy:
// ostatnie 30 % obrotu na 170 (tak jak przy kalibracji 255 imp. = 90 st.), ostatnie 150 imp. jazdy na 170.
const int  TURN_PWM_FINISH  = 200;   // 28.11 22:00: bylo 170 na ostatnie 30 % – obrot wygladal "na recznym"
const int  DRIVE_PWM_FINISH = 200;
const long DRIVE_SLOW_ZONE  = 80;
const int  BOOST = 60;                // zaciecie (brak impulsow przez STALL_MS): +60 PWM na KICK_MS.
                                      // Wczesniej pelne 255 – potrafilo zerwac przyczepnosc i obrot konczyl sie na ok. 35 st.
const int  PWM_START = 140;           // lagodny start od tego PWM... (bylo 90 – za dlugo sie zbieral)
const unsigned long RAMP_MS = 200;    // ...do mocy jazdy w tym czasie
const float KP_STRAIGHT = 4.0;        // korekcja prosto: PWM na 1 impuls roznicy lewy-prawy
const int  CORR_MAX = 60;
const unsigned long BRAKE_MS = 100;   // hamowanie silnikiem po ruchu
const unsigned long TURN_TIMEOUT = 4000;  // bezpiecznik obrotu. Bylo 2 s: przy slabszych bateriach obrot nie zdazal
                                          // dojsc do 255 imp. i konczyl sie na ok. 75-80 st.
const unsigned long STALL_MS = 150;   // brak impulsow przez tyle ms = kolo stoi -> krotkie dopalenie (BOOST)
const unsigned long KICK_MS  = 120;
// Jazda na odleglosc zamiast na czas (28.11): po obrocie autko jechalo tylko kawalek, bo obrot zjadal czas ruchu.
// Teraz przod/tyl i jazda po obrocie = zawsze drivePulses impulsow (ustawienie na stronie /settings).
const unsigned long DRIVE_TIMEOUT = 6000; // bezpiecznik: jazda prosto max 6 s (np. gdy kola stoja na przeszkodzie)
const unsigned long TURN_EST_MS  = 1200;  // ile mniej wiecej trwa obrot o 90 st. na PWM 170 (tylko do animacji na stronie)
const unsigned long DRIVE_EST_MS = 3000;  // ile mniej wiecej trwa przejazd (tylko do odliczania na stronie)
Preferences prefs;
// przycisk Copy CSV + pauza odswiezania na stronach /moves i /noise
const char* JSC = "<script>let paused=false;function cp(){const t=document.getElementById('csv').textContent,a=document.createElement('textarea');a.value=t;a.style.position='fixed';a.style.opacity='0';document.body.appendChild(a);a.select();let ok=false;try{ok=document.execCommand('copy')}catch(e){}a.remove();document.getElementById('cpm').textContent=ok?'Copied':'Copy blocked: Pause refresh, select the text below and press Cmd+C';}"
  "function tg(){paused=!paused;document.getElementById('pb').textContent=paused?'Resume refresh':'Pause refresh';}"
  // 30.11: odswiezanie co 3 s nie przeladowuje strony, gdy cos jest zaznaczone (mozna kopiowac z tabel), pauza zatrzymuje cala strone
  "setInterval(()=>{if(!paused&&!String(window.getSelection()).length)location.reload()},3000);</script>"
  "<div style='position:sticky;top:0;z-index:9;background:#111318;padding:8px 0;border-bottom:1px solid #2b313b'><button onclick='cp()' style='font-size:15px;padding:10px 16px;border-radius:8px;border:0;background:#2e7d32;color:#fff'>Copy CSV</button> "
  "<button id='pb' onclick='tg()' style='font-size:15px;padding:10px 16px;border-radius:8px;border:0;background:#2b313b;color:#e8eaed'>Pause refresh</button> <span id='cpm'></span></div>";
void loadSettings() {
  prefs.begin("soundcar", true);
  drivePwm     = prefs.getInt("dpwm", DRIVE_PWM_DEF);
  turnPwm      = prefs.getInt("tpwm", TURN_PWM_DEF);
  turnPulses90 = prefs.getLong("t90", TURN_PULSES_90_DEF);
  turnPulsesL90  = prefs.getLong("tl90", TURN_PULSES_L90_DEF);
  turnPulsesR180 = prefs.getLong("tr180", TURN_PULSES_R180_DEF);
  turnPulsesL180 = prefs.getLong("tl180", TURN_PULSES_L180_DEF);
  chaseStopAmp   = prefs.getFloat("cstop", 20.0f);
  chaseMinAmp    = prefs.getFloat("cmin", 6.0f);
  chaseBase      = prefs.getInt("cbase", 210);
  chaseGain      = prefs.getFloat("cgain", 2.0f);
  chaseSpinDeg   = prefs.getFloat("cspin", 45.0f);
  chaseMemMs     = prefs.getInt("cmem", 400);
  drivePulses  = prefs.getLong("dpul", DRIVE_PULSES_DEF);
  turnBalance  = prefs.getBool("bal", TURN_BALANCE_DEF);
  toneMode     = prefs.getBool("tone", false);
  phaseMode    = prefs.getBool("phase", false);
  stayMode     = prefs.getBool("stay", false);
  prefs.end();
}
void saveSettings() {
  prefs.begin("soundcar", false);
  prefs.putInt("dpwm", drivePwm);  prefs.putInt("tpwm", turnPwm);
  prefs.putLong("t90", turnPulses90); prefs.putLong("dpul", drivePulses);
  prefs.putLong("tl90", turnPulsesL90); prefs.putLong("tr180", turnPulsesR180); prefs.putLong("tl180", turnPulsesL180); prefs.putFloat("cstop", chaseStopAmp);
  prefs.putFloat("cmin", chaseMinAmp); prefs.putInt("cbase", chaseBase); prefs.putFloat("cgain", chaseGain);
  prefs.putFloat("cspin", chaseSpinDeg); prefs.putInt("cmem", chaseMemMs);
  prefs.putBool("bal", turnBalance);
  prefs.putBool("tone", toneMode);
  prefs.putBool("phase", phaseMode);
  prefs.putBool("stay", stayMode);
  prefs.end();
}

// Stan animacji "plamki" swiatla na ringu
float ringPosFrom = RING_FRONT, ringPosTo = RING_FRONT;
uint16_t ringHueFrom = HUE_FRONT, ringHueTo = HUE_FRONT;
unsigned long ringAnimStart = 0, ringAnimDuration = 0;
bool ringPointActive = false;

// === WiFi CONFIGURATION ===
const char* ssid = "ESP32_Microfon";
const char* password = "12345678";

// ===== MIKROFONY MAX4466 =====
// Glosnosc mikrofonu = szczyt - dolek sygnalu w oknie 50 ms (MAX4466 daje fale wokol ~1950)
// Test 4 mikrofonow obok siebie 23.10 (szczyty):
//   bez filtra: cisza do ~185, mowa z 1 m do ~390, klask z 2 m ~450-2500, klask z 2,5 m ~400-1060
//   z filtrem:  cisza do ~105, mowa z 1 m do ~200, klask z 2 m ~375-1270
const bool USE_FILTER = false;                // filtr niskich tonow - decyzja po tescie kierunku na krzyzu
const float HP_CUTOFF_HZ = 1000.0;            // filtr: oslabia dzwieki ponizej ~1 kHz
const int SOUND_THRESHOLD = USE_FILTER ? 300 : 450;   // od ilu szczyt liczy sie jako dzwiek (ponad mowa z 1 m)
const unsigned long MIC_WINDOW_MS = 50;       // okno pomiaru glosnosci
const int MIC_PINS[4] = {MIC_PIN_1, MIC_PIN_2, MIC_PIN_3, MIC_PIN_4};   // lewy, prawy, przod, tyl
const bool MIC_CONNECTED[4] = {true, true, true, true};   // wszystkie 4 mikrofony podlaczone
const float MIC_GAIN[4] = {1.22, 0.88, 0.98, 0.93};       // wyrownanie czulosci z kapsulami (26.10: test 40/40 z 2 m)
// false (domyslnie): wygrywa najglosniejszy dzwiek z calych 4 s zbierania (np. 2 osoby klaszcza z 2 stron).
// true: liczy sie tylko pierwszy dzwiek (ok. 0,1 s od przekroczenia progu), potem szczyty sie nie zmieniaja.
const bool FIRST_SOUND_ONLY = false;
const unsigned long FIRST_SOUND_MS = 60;

// Variables for the step-based mode
// Staly cykl: 1 s sygnal + 4 s sluchania + 3 s jazdy = 8 s
enum State { SIGNAL, COLLECTING, EXECUTING };
State currentState = SIGNAL;

unsigned long stateStartTime = 0;
const unsigned long COLLECT_DURATION = 4000;  // 4 s zbierania dzwieku
const unsigned long EXECUTE_DURATION = 3000;  // 3 s ruchu (przy skrecie: obrot 0,6 s + 2,4 s prosto)
const unsigned long SIGNAL_DURATION  = 1000;  // 1 s: 2 bialy migniecia = "zaraz slucham" (autko stoi, tez sie uspokaja)

// Variables for storing the peak values
int maxValues[4] = {0, 0, 0, 0};
int lastPeaks[4] = {0, 0, 0, 0};    // szczyty z ostatniego sluchania (dla strony WWW)
unsigned long firstSoundAt = 0;   // kiedy w tym zbieraniu pierwszy raz przekroczono prog (0 = jeszcze nie)
bool soundLocked = false;         // true = szczyty zamrozone (FIRST_SOUND_ONLY)
String lastDirection = "none";
int lastRed = 0, lastGreen = 0, lastBlue = 0;

// true = autko jeszcze sie obraca, po obrocie jedzie prosto
bool turning = false;

String getDirectionFromMax();
void noiseAddWindow();

// ----- enkodery i sterowanie silnikami -----
volatile long encL = 0, encR = 0;
void IRAM_ATTR encIsrL() { encL++; }
void IRAM_ATTR encIsrR() { encR++; }
enum DriveMode { D_STOP, D_STRAIGHT, D_TURN, D_BRAKE };
DriveMode dMode = D_STOP;
int dDir = 1;                 // prosto: 1 przod, -1 tyl;  obrot: 1 prawo, -1 lewo
long dTarget = 0;
unsigned long dStart = 0, dLastCtl = 0;
unsigned long dMoveStart = 0, dLastPulseMs = 0, dKickUntil = 0;
long dLastSum = 0; char dKind = '-'; bool dTimedOut = false; int dKicks = 0; int dPwm = 0;
unsigned long turnTimeoutMs = TURN_TIMEOUT;   // bezpiecznik biezacego obrotu (dluzszy obrot = dluzszy limit, 30.11)
// log ruchow (strona /moves): kazdy obrot i przejazd
struct MoveRec { int n; char kind; int pwm; long target; long L, R; unsigned long ms; bool timeout; int kicks; };
MoveRec moveLog[40]; int moveCount = 0, moveHead = 0, moveN = 0;
long lastTurnPulses = 0;      // ile impulsow wyszlo przy ostatnim obrocie (Serial)

void setMotorRaw(int l, int r) {   // -255..255, dodatnie = do przodu
  digitalWrite(IN1, l > 0);  digitalWrite(IN2, l < 0);
  digitalWrite(IN3, r < 0);  digitalWrite(IN4, r > 0);
  analogWrite(ENA, constrain(abs(l), 0, 255));
  analogWrite(ENB, constrain(abs(r), 0, 255));
}
void brakeMotors() {          // L298N: oba wejscia HIGH = hamowanie
  digitalWrite(IN1, HIGH); digitalWrite(IN2, HIGH); digitalWrite(IN3, HIGH); digitalWrite(IN4, HIGH);
  analogWrite(ENA, 255); analogWrite(ENB, 255);
}
void encReset() { noInterrupts(); encL = encR = 0; interrupts(); }
void driveStraight(int dir) {
  encReset(); dDir = dir; dTarget = drivePulses; dMode = D_STRAIGHT; dStart = millis();
  dMoveStart = dLastPulseMs = dStart; dLastSum = 0; dKickUntil = 0; dTimedOut = false; dKicks = 0; dKind = dir > 0 ? 'F' : 'B'; dPwm = drivePwm;
  if (USE_ENCODERS) setMotorRaw(dir * PWM_START, dir * PWM_START);
  else setMotorRaw(dir * 255, dir * 255);
}
void driveTurn(int dir, long pulses) {
  encReset(); dDir = dir; dTarget = pulses; dMode = D_TURN; dStart = millis();
  turnTimeoutMs = (unsigned long)(TURN_TIMEOUT * max(1.0f, pulses / (float)turnPulses90));
  dMoveStart = dLastPulseMs = dStart; dLastSum = 0; dKickUntil = 0; dTimedOut = false; dKicks = 0; dKind = dir > 0 ? 'R' : 'L'; dPwm = turnPwm;
  int p = USE_ENCODERS ? turnPwm : 255;
  setMotorRaw(dir * p, -dir * p);
}
void driveStop() { dMode = D_STOP; setMotorRaw(0, 0); }
void driveTick() {
  unsigned long now = millis();
  if (now - dLastCtl < 10) return;
  dLastCtl = now;
  unsigned long t = now - dStart;
  // wykrywanie zaciecia: jesli przez STALL_MS nie przybyl zaden impuls -> dopalenie +BOOST na KICK_MS
  bool kick = false;
  if (USE_ENCODERS && (dMode == D_TURN || (dMode == D_STRAIGHT && t > RAMP_MS))) {   // przy jezdzie prosto dopiero po lagodnym starcie
    long sum = encL + encR;
    if (sum != dLastSum) { dLastSum = sum; dLastPulseMs = now; }
    else if (now - dLastPulseMs > STALL_MS && now >= dKickUntil) { dKickUntil = now + KICK_MS; dLastPulseMs = now; dKicks++; }
    kick = now < dKickUntil;
  }
  if (dMode == D_STRAIGHT && USE_ENCODERS && ((encL + encR) / 2 >= dTarget || t >= DRIVE_TIMEOUT)) {
    dTimedOut = (encL + encR) / 2 < dTarget;
    brakeMotors(); dMode = D_BRAKE; dStart = now;   // przejechane DRIVE_PULSES -> hamowanie
  } else if (dMode == D_STRAIGHT && USE_ENCODERS) {
    float ramp = min(1.0f, t / (float)RAMP_MS);
    int base = PWM_START + (drivePwm - PWM_START) * ramp;
    if (dTarget - (encL + encR) / 2 < DRIVE_SLOW_ZONE) base = min(base, DRIVE_PWM_FINISH);   // dojazd wolniej
    long err = encL - encR;                       // lewy szybszy -> zwolnij lewy, przyspiesz prawy
    int corr = constrain((int)(KP_STRAIGHT * err), -CORR_MAX, CORR_MAX);
    int boost = kick ? BOOST : 0;
    setMotorRaw(dDir * constrain(base - corr + boost, 0, 255), dDir * constrain(base + corr + boost, 0, 255));
  } else if (dMode == D_TURN) {
    bool done = USE_ENCODERS ? ((encL + encR) / 2 >= dTarget || t >= turnTimeoutMs) : (t >= TURN_DURATION);
    if (done) { dTimedOut = USE_ENCODERS && (encL + encR) / 2 < dTarget; brakeMotors(); dMode = D_BRAKE; dStart = now; }
    else if (USE_ENCODERS) {
      // koncowka obrotu (ostatnie 30 %) zawsze na TURN_PWM_FINISH -> ten sam wybieg po hamowaniu = staly kat
      long avg = (encL + encR) / 2;
      int p = (avg * 100 >= dTarget * 85) ? min(turnPwm, TURN_PWM_FINISH) : turnPwm;   // ostatnie 15 % wolniej
      int pl = p, pr = p;
      if (turnBalance) {   // tylko DOPALAMY wolniejsze kolo, szybszego nie zwalniamy
        long err = encL - encR;
        int corr = constrain((int)(KP_STRAIGHT * (err > 0 ? err : -err)), 0, CORR_MAX);
        if (err > 0) pr += corr; else pl += corr;
      }
      if (kick) { pl += BOOST; pr += BOOST; }
      setMotorRaw(dDir * min(255, pl), -dDir * min(255, pr));
    }
  } else if (dMode == D_BRAKE && t >= BRAKE_MS) {
    setMotorRaw(0, 0); dMode = D_STOP;
    MoveRec& m = moveLog[moveHead];
    m.n = ++moveN; m.kind = dKind; m.pwm = dPwm; m.target = dTarget; m.L = encL; m.R = encR;
    m.ms = now - dMoveStart; m.timeout = dTimedOut; m.kicks = dKicks;
    moveHead = (moveHead + 1) % 40; if (moveCount < 40) moveCount++;
    lastTurnPulses = (encL + encR) / 2;
    Serial.printf("MOVE done: L=%ld R=%ld pulses (target %ld)\n", (long)encL, (long)encR, dTarget);
  }
}

// ===== LED RING FUNCTIONS =====
// Plamka stoi w jednym miejscu
void ringPoint(float pos, uint16_t hue) {
  ringPosFrom = ringPosTo = pos;
  ringHueFrom = ringHueTo = hue;
  ringAnimDuration = 0;
  ringPointActive = true;
}

// Plamka plynnie przesuwa sie z jednego miejsca w drugie (i zmienia kolor)
void ringMove(float fromPos, float toPos, uint16_t fromHue, uint16_t toHue, unsigned long duration) {
  ringPosFrom = fromPos;   ringPosTo = toPos;
  ringHueFrom = fromHue;   ringHueTo = toHue;
  ringAnimStart = millis();
  ringAnimDuration = duration;
  ringPointActive = true;
}

void ringOff() {
  ringPointActive = false;
}

// Rysuje plamke: srodek na 100%, sasiednie diody na 50%
void drawPoint(float pos, uint16_t hue) {
  for (int i = 0; i < RING_LEDS; i++) {
    float d = fabs(i - pos);
    if (d > RING_LEDS / 2) d = RING_LEDS - d;   // odleglosc po okregu
    float b = 1.0 - d / 2.0;
    if (b < 0) b = 0;
    ring.setPixelColor(i, ring.ColorHSV(hue, 255, (uint8_t)(255 * b)));
  }
}

// Animacja "slucham": slaby bialy punkt z ogonem kreci sie dookola
void drawListening() {
  float pos = fmod(millis() / 60.0, RING_LEDS);
  for (int i = 0; i < RING_LEDS; i++) {
    float d = pos - i;
    if (d < 0) d += RING_LEDS;                  // ogon za punktem
    float b = 1.0 - d / 5.0;
    if (b < 0) b = 0;
    uint8_t v = 60 * b;
    ring.setPixelColor(i, v, v, v);
  }
}

// Sygnal przed zbieraniem: 2 migniecia calym ringiem na bialo (po 250 ms)
// Przy jasnosci 40/255 to ok. 0,2 A, wiec USB spokojnie daje rade
void drawSignal() {
  unsigned long t = millis() - stateStartTime;
  bool on = (t < 250) || (t >= 500 && t < 750);
  uint8_t v = on ? 255 : 0;
  for (int i = 0; i < RING_LEDS; i++) {
    ring.setPixelColor(i, v, v, v);
  }
}

// Wolane w loop() co ~20 ms
void updateRing() {
  if (!RING_ENABLED) {               // test zaklocen: ring zgaszony na stale
    static bool cleared = false;
    if (!cleared) { ring.clear(); ring.show(); cleared = true; }
    return;
  }
  static unsigned long lastDraw = 0;
  if (millis() - lastDraw < 20) return;
  lastDraw = millis();

  if (ringPointActive) {             // autko jedzie / obraca sie
    float t = 1.0;
    if (turning && USE_ENCODERS && dTarget > 0) {
      t = (float)((encL + encR) / 2) / dTarget;    // plamka idzie razem z obrotem (z enkoderow), nie na czas
      if (t > 1.0) t = 1.0;
    } else if (ringAnimDuration > 0) {
      t = (float)(millis() - ringAnimStart) / ringAnimDuration;
      if (t > 1.0) t = 1.0;
    }
    float pos = ringPosFrom + (ringPosTo - ringPosFrom) * t;
    uint16_t hue = ringHueFrom + (int32_t)(ringHueTo - ringHueFrom) * t;
    drawPoint(pos, hue);
  } else if (currentState == SIGNAL) {
    drawSignal();
  } else if (currentState == COLLECTING && toneMode && phaseMode) {
    // tryb 440 Hz (01.12): plamka na zywo na diodzie kata z fazy (15 st. na diode), kolor najblizszego mikrofonu
    float liveAng = toneLiveReady() ? liveAngF : -1;   // kat po filtrze skokow (liveUpdate w loop)
    if (liveAng >= 0) {
      const uint16_t HUES[4] = {HUE_FRONT, HUE_RIGHT, HUE_BACK, HUE_LEFT};
      drawPoint(fmodf(RING_FRONT + liveAng / 15.0f, 24.0f), HUES[((int)lroundf(liveAng / 90.0f)) % 4]);
    } else drawListening();   // tonu nie slychac -> bialy obrot
  } else if (currentState == COLLECTING) {
    // na zywo pokazuje mikrofon z najwyzszym dotychczasowym szczytem
    String dir = getDirectionFromMax();
    if      (dir == "left")  drawPoint(RING_LEFT,  HUE_LEFT);
    else if (dir == "right") drawPoint(RING_RIGHT, HUE_RIGHT);
    else if (dir == "up")    drawPoint(RING_FRONT, HUE_FRONT);
    else if (dir == "down")  drawPoint(RING_BACK,  HUE_BACK);
    else                     drawListening();   // nic nie przekroczylo progu -> bialy obrot
  } else {
    ring.clear();
  }
  ring.show();
}

// ===== CAR CONTROL FUNCTIONS =====
void stopMotors()
{
  driveStop();
  turning = false;
  ringOff();
}

void forward()
{
  driveStraight(1);
  ringPoint(RING_FRONT, HUE_FRONT);
  Serial.println("🚗 CAR: GOING FORWARD");
}

void backward()
{
  driveStraight(-1);
  ringPoint(RING_BACK, HUE_BACK);
  Serial.println("🚗 CAR: GOING BACKWARD");
}

void left()
{
  driveTurn(-1, turnPulsesL90);
  turning = true;
  // podczas obrotu plamka plynie z lewej (6) do przodu (12), zolty -> zielony
  ringMove(RING_LEFT, RING_FRONT, HUE_LEFT, HUE_FRONT, TURN_DURATION);
  Serial.println("🚗 CAR: TURNING LEFT AND GOING FORWARD");
}

void right()
{
  driveTurn(1, turnPulses90);
  turning = true;
  // podczas obrotu plamka plynie z prawej (18) do przodu (12), niebieski -> zielony
  ringMove(RING_RIGHT, RING_FRONT, HUE_RIGHT, HUE_FRONT, TURN_DURATION);
  Serial.println("🚗 CAR: TURNING RIGHT AND GOING FORWARD");
}

// impulsy na obrot o kat a (0-180 st.) w strone dir (+1 prawo, -1 lewo): do 90 st. proporcjonalnie,
// 90-180 st. linia miedzy punktami kalibracji 90 i 180 st. danej strony
long turnPulsesFor(int dir, float a)
{
  float p90 = dir > 0 ? turnPulses90 : turnPulsesL90, p180 = dir > 0 ? turnPulsesR180 : turnPulsesL180;
  if (a <= 90.0f) return lroundf(a / 90.0f * p90);
  return lroundf(p90 + (a - 90.0f) / 90.0f * (p180 - p90));
}

// obrot o dokladny kat (tryb 440 Hz), potem jazda prosto (jak po zwyklym obrocie)
void turnByAngle(float turnDeg)
{
  int dir = turnDeg > 0 ? 1 : -1;
  float a = fabsf(turnDeg);
  long pulses = turnPulsesFor(dir, a);
  if (pulses < 10) pulses = 10;
  driveTurn(dir, pulses);
  turning = true;
  // plamka plynie od diody kierunku dzwieku do przodu (12); 15 st. na diode
  float from = dir > 0 ? RING_FRONT + a / 15.0f : RING_FRONT - a / 15.0f;
  float s = dir > 0 ? a : 360.0f - a;          // kat dzwieku 0-360
  int q = ((int)lroundf(s / 90.0f)) % 4;       // najblizszy mikrofon: 0 przod, 1 prawo, 2 tyl, 3 lewo
  const uint16_t HUES[4] = {HUE_FRONT, HUE_RIGHT, HUE_BACK, HUE_LEFT};
  ringMove(from, RING_FRONT, HUES[q], HUE_FRONT, TURN_DURATION);
  Serial.printf("🚗 CAR: TURNING %s %.0f deg (%ld pulses) AND GOING FORWARD\n", dir > 0 ? "RIGHT" : "LEFT", a, pulses);
}

// tryb "stoi w miejscu": silniki wylaczone, plamka na ringu stoi na kierunku dzwieku (autko sie nie obraca, wiec dzwiek zostaje tam)
void stayShow(String direction)
{
  driveStop();
  turning = false;
  if (toneMode && phaseMode && lastAngle >= 0) {
    const uint16_t HUES[4] = {HUE_FRONT, HUE_RIGHT, HUE_BACK, HUE_LEFT};
    ringPoint(fmodf(RING_FRONT + lastAngle / 15.0f, 24.0f), HUES[((int)lroundf(lastAngle / 90.0f)) % 4]);
    Serial.printf("CAR STAYS: sound at %.0f deg (would turn %.0f deg)\n", lastAngle, lastTurn);
    return;
  }
  if      (direction == "left")  ringPoint(RING_LEFT,  HUE_LEFT);
  else if (direction == "right") ringPoint(RING_RIGHT, HUE_RIGHT);
  else if (direction == "up")    ringPoint(RING_FRONT, HUE_FRONT);
  else if (direction == "down")  ringPoint(RING_BACK,  HUE_BACK);
  Serial.println("CAR STAYS: sound from " + direction);
}

void executeDirection(String direction)
{
  if (stayMode) { stayShow(direction); return; }
  if (toneMode && phaseMode && (direction == "left" || direction == "right")) {
    turnByAngle(lastTurn);
    return;
  }
  if (direction == "up") {
    forward();
  } else if (direction == "down") {
    backward();
  } else if (direction == "left") {
    left();
  } else if (direction == "right") {
    right();
  }
}

// ===== MICROPHONE FUNCTIONS =====
String getDirectionFromMax() {
  // wygrywa mikrofon z najwyzszym szczytem powyzej progu (przy remisie pierwszy z kolei)
  const char* DIRS[4] = {"left", "right", "up", "down"};
  int best = -1, bestVal = SOUND_THRESHOLD;
  for (int i = 0; i < 4; i++) {
    if (MIC_CONNECTED[i] && maxValues[i] > bestVal) { bestVal = maxValues[i]; best = i; }
  }
  return best < 0 ? "none" : DIRS[best];
}

// ===== ODCZYT MIKROFONOW (w loop, niezaleznie od strony WWW) =====
int   micWinMin[4], micWinMax[4];
float micWinFMin[4], micWinFMax[4];
float hpPrevX[4], hpY[4];
float hpAlpha = 0.7;
long  micWinCount = 0;
unsigned long micWinStartUs = 0;
int   micLevel[4] = {0, 0, 0, 0};   // ostatnia glosnosc kazdego mikrofonu (do strony WWW)
long  micWinSum[4] = {0, 0, 0, 0};  // do sredniej (DC) w oknie
int   micDC[4] = {0, 0, 0, 0};      // srednia z okna, powinna byc ok. 1950

// ===== TRYB TON 3 kHz (29.11) =====
// Pomiar POLAR_TEST 29.11 (kapsuly, 0,5 m, koc): przy 3 kHz wlasciwy mikrofon wygrywa w 11-12 z 12 kierunkow,
// przy 1 kHz tylko w 4-7 z 12 (fala 34 cm – kapsuly prawie nie kieruja, decyduja odbicia).
// W czasie sluchania dla kazdego mikrofonu liczymy amplitude tonu 3 kHz metoda najmniejszych kwadratow
// (dopasowanie a*sin + b*cos + c, czas kazdej probki z micros()) – tak samo jak w POLAR_TEST.
const uint32_t TONE_HZ_AMP   = 3000;   // "Tone 3 kHz": wygrywa najglosniejszy mikrofon
const uint32_t TONE_HZ_PHASE = 440;    // "Angle 440 Hz": kat z roznicy faz (30.11)
uint32_t toneHzCur = TONE_HZ_AMP;      // czestotliwosc biezacego sluchania (ustawiana w toneReset)
// 01.12: zaraz po bialym mignieciu ringu tor mikrofonow jeszcze "dochodzi do siebie" (skok pradu) – przez pierwsze
// chwile sluchania dopasowanie tonu z kilkudziesieciu probek dawalo przypadkowe amplitudy i katy (migniecie kierunkow).
const unsigned long TONE_SETTLE_MS = 200;   // tyle pierwszych ms sluchania nie wchodzi do dopasowania tonu
const unsigned long TONE_LIVE_MS   = 700;   // od kiedy pokazywac ton/kat na zywo (ring + strona); wczesniej za malo danych
bool toneLiveReady() { return currentState == COLLECTING && millis() - stateStartTime >= TONE_LIVE_MS; }
const float TONE_MIN = 3.0f;       // ponizej tej amplitudy = tonu nie ma (cisza ok. 0,2-0,4)
float tS[4][9];                    // sumy: Sss, Scc, Ssc, Ss, Sc, Sxs, Sxc, Sx, N
unsigned long toneT0 = 0;
float toneAmp[4] = {0, 0, 0, 0};   // amplitudy z ostatniego sluchania (po MIC_GAIN)
void toneDecay(float k) { for (int i = 0; i < 4; i++) for (int j = 0; j < 9; j++) tS[i][j] *= k; }
void toneReset() { for (int i = 0; i < 4; i++) for (int k = 0; k < 9; k++) tS[i][k] = 0; toneT0 = micros(); toneHzCur = phaseMode ? TONE_HZ_PHASE : TONE_HZ_AMP; }
void toneAdd(int i, int x, unsigned long tus) {
  uint64_t ph = ((uint64_t)(tus - toneT0) * (uint64_t)toneHzCur) % 1000000ULL;   // faza tonu bez utraty dokladnosci
  float a = ph * (6.2831853f / 1000000.0f);
  float sn = sinf(a), cs = cosf(a), v = (float)(x - micDC[i]);
  float* q = tS[i];
  q[0] += sn * sn; q[1] += cs * cs; q[2] += sn * cs; q[3] += sn; q[4] += cs;
  q[5] += v * sn;  q[6] += v * cs;  q[7] += v;      q[8] += 1;
}
// dopasowanie a*sin + b*cos + c: amplituda (po MIC_GAIN) i faza = atan2(b, a) w stopniach – tak samo jak POLAR_TEST
bool toneFit(int i, float& amp, float& phDeg) {
  float* q = tS[i];
  amp = 0; phDeg = 0;
  if (q[8] < 50) return false;
  float M[3][3] = {{q[0], q[2], q[3]}, {q[2], q[1], q[4]}, {q[3], q[4], q[8]}};
  float R[3] = {q[5], q[6], q[7]};
  float det = M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) + M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0]);
  if (fabsf(det) < 1e-6f) return false;
  float da = R[0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (R[1] * M[2][2] - M[1][2] * R[2]) + M[0][2] * (R[1] * M[2][1] - M[1][1] * R[2]);
  float db = M[0][0] * (R[1] * M[2][2] - M[1][2] * R[2]) - R[0] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) + M[0][2] * (M[1][0] * R[2] - R[1] * M[2][0]);
  float a = da / det, b = db / det;
  amp = sqrtf(a * a + b * b) * MIC_GAIN[i];
  phDeg = atan2f(b, a) * 57.29578f;
  return true;
}
float toneSolve(int i) { float a, p; toneFit(i, a, p); return a; }   // sama amplituda
String toneDirection() {
  const char* DIRS[4] = {"left", "right", "up", "down"};
  int best = -1; float bv = TONE_MIN;
  for (int i = 0; i < 4; i++) { toneAmp[i] = MIC_CONNECTED[i] ? toneSolve(i) : 0; if (toneAmp[i] > bv) { bv = toneAmp[i]; best = i; } }
  return best < 0 ? "none" : DIRS[best];
}
// ===== TRYB KAT 440 Hz (30.11) =====
// POLAR_TEST 30.11 (0,5 m): przy 440 Hz glosnosc prawie nic nie mowi o kierunku (fala 78 cm), ale faza tak:
// mowi, ktory mikrofon uslyszal fale pierwszy. dRL = faza R - faza L, dFB = faza F - faza B (stopnie, -180..180).
// kat = atan2(dRL - PH_OFF_RL, (dFB - PH_OFF_FB) / PH_RATIO); 0 = przod, 90 = prawo, 180 = tyl, 270 = lewo.
// Prosto z przodu / z tylu dFB lezy przy granicy +-180 st., wtedy przod/tyl rozstrzyga glosniejszy z F i B.
// Kalibracja z 21 pomiarow z kapsulami (12 katow): sredni blad 6 st., max 18 st.; sprawdzian krzyzowy (kat pominiety
// przy kalibracji): sredni 11 st., max 19 st. Bez kapsul (45 pomiarow): 9 st. / 13 st.
const float PH_OFF_RL = -8.0f;    // przesuniecie fazy R-L (rozne opoznienia torow mikrofonow) [st.]
const float PH_OFF_FB = 6.0f;     // przesuniecie fazy F-B [st.]
const float PH_RATIO  = 1.1f;     // os F-B ma troche wiekszy rozrzut fazy niz os L-R
const float PH_EDGE   = 140.0f;   // |dFB| powyzej tego = przy granicy, przod/tyl z glosnosci F i B
const float ANGLE_DEADBAND = 10.0f;   // obrot mniejszy niz tyle stopni -> od razu jazda prosto
float tonePh[4] = {0, 0, 0, 0};       // fazy z ostatniego sluchania [st.]
float wrap180(float x) { while (x > 180.0f) x -= 360.0f; while (x < -180.0f) x += 360.0f; return x; }
// kat z aktualnych sum (nic nie zmienia, mozna wolac na zywo); false = tonu nie slychac
bool phaseAngle(float* amp, float* ph, float& ang, float& dRL, float& dFB) {
  float mx = 0;
  for (int i = 0; i < 4; i++) { toneFit(i, amp[i], ph[i]); if (MIC_CONNECTED[i] && amp[i] > mx) mx = amp[i]; }
  dRL = wrap180(ph[1] - ph[0]);
  dFB = wrap180(ph[2] - ph[3]);
  if (mx < TONE_MIN) { ang = -1; return false; }
  float x = wrap180(dRL - PH_OFF_RL), y = wrap180(dFB - PH_OFF_FB);
  if (fabsf(y) > PH_EDGE) y = (amp[2] >= amp[3]) ? fabsf(y) : -fabsf(y);
  ang = atan2f(x, y / PH_RATIO) * 57.29578f;
  if (ang < 0) ang += 360.0f;
  return true;
}
// ===== 07.12: kat na zywo bez przeskokow (ring w trybie 440 Hz, Follow live, Chase) =====
// Przod lezy przy granicy +-180 st. roznicy faz F-B, tam przod/tyl rozstrzyga glosnosc F i B (roznica tylko 1,2-1,7x),
// wiec pojedynczy zaszumiony odczyt potrafil przerzucic kierunek na tyl. Telefon nie przeskakuje o 180 st. w 0,1 s.
const float LIVE_MIN_AMP   = 4.0f;    // ponizej tej amplitudy nie pokazujemy kierunku (cisza 0,2-0,4; najslabsze dobre pomiary z 0,5 m ok. 4,6)
const float LIVE_JUMP_DEG  = 100.0f;  // zmiana kata wieksza niz tyle...
const int   LIVE_JUMP_N    = 3;       // ...przyjmowana dopiero po 3 zgodnych odczytach z rzedu (0,3 s)
const unsigned long LIVE_HOLD_MS = 500;   // krotka utrata tonu: trzymaj ostatni kierunek zamiast bialego obrotu
void liveReset() { liveAngF = -1; liveMx = 0; lfCand = -1; lfCnt = 0; lfLastOk = 0; }
float angDist(float a, float b) { return fabsf(wrap180(a - b)); }
// wolane co 100 ms w czasie sluchania w trybie 440 Hz
void liveUpdate() {
  float am[4], ph[4], a, dr, df;
  bool ok = phaseAngle(am, ph, a, dr, df);
  liveMx = 0; for (int i = 0; i < 4; i++) if (MIC_CONNECTED[i]) liveMx = max(liveMx, am[i]);
  unsigned long now = millis();
  if (!ok || liveMx < LIVE_MIN_AMP) {
    if (liveAngF >= 0 && now - lfLastOk <= LIVE_HOLD_MS) return;   // chwilowa utrata tonu
    liveAngF = -1; lfCnt = 0; return;
  }
  lfLastOk = now;
  if (liveAngF < 0) {                                  // pierwszy kierunek: 2 zgodne odczyty z rzedu
    if (lfCnt > 0 && angDist(a, lfCand) <= 45.0f) lfCnt++; else { lfCand = a; lfCnt = 1; }
    if (lfCnt >= 2) { liveAngF = a; lfCnt = 0; }
    return;
  }
  if (angDist(a, liveAngF) <= LIVE_JUMP_DEG) { liveAngF = a; lfCnt = 0; return; }
  if (lfCnt > 0 && angDist(a, lfCand) <= 45.0f) lfCnt++; else { lfCand = a; lfCnt = 1; }
  if (lfCnt >= LIVE_JUMP_N) { liveAngF = a; lfCnt = 0; }
}

String phaseDirection() {   // decyzja w trybie 440 Hz
  float a;
  if (!phaseAngle(toneAmp, tonePh, a, lastDRL, lastDFB)) { lastAngle = -1; lastTurn = 0; return "none"; }
  lastAngle = a;
  lastTurn = a <= 180.0f ? a : a - 360.0f;
  if (fabsf(lastTurn) < ANGLE_DEADBAND) return "up";
  return lastTurn > 0 ? "right" : "left";
}

// log decyzji (strona /moves): co slyszal kazdy mikrofon i jaki kierunek wybral
// mode: 'c' klaskanie, 't' ton 3 kHz, 'p' ton 440 Hz (kat z fazy)
struct DecRec { int n; char mode; float v[4]; char dir[6]; float ang, turn, dRL, dFB; };
DecRec decLog[40]; int decCount = 0, decHead = 0, decN = 0;
void decPush(char mode, const float* v, const String& dir) {
  DecRec& d = decLog[decHead];
  d.n = ++decN; d.mode = mode;
  for (int i = 0; i < 4; i++) d.v[i] = v[i];
  strncpy(d.dir, dir.c_str(), 5); d.dir[5] = 0;
  d.ang = mode == 'p' ? lastAngle : -1; d.turn = mode == 'p' ? lastTurn : 0;
  d.dRL = mode == 'p' ? lastDRL : 0;    d.dFB = mode == 'p' ? lastDFB : 0;
  decHead = (decHead + 1) % 40; if (decCount < 40) decCount++;
}

// Diagnostyka w Serial Monitorze (115200), co ok. 250 ms:
//   DIAG <faza> | lv L R F B (glosnosc) | dc L R F B (srodek sygnalu, ok. 1950) | n (probek w oknie, ok. 190)
const bool DIAG_SERIAL = true;

void micResetWindow() {
  for (int i = 0; i < 4; i++) {
    micWinMin[i] = 4095;  micWinMax[i] = 0;
    micWinFMin[i] = 1e9;  micWinFMax[i] = -1e9;
    micWinSum[i] = 0;
  }
  micWinCount = 0;
  micWinStartUs = micros();
}

void micSample() {
  for (int i = 0; i < 4; i++) {
    if (!MIC_CONNECTED[i]) continue;
    int x = analogRead(MIC_PINS[i]);
    if (toneMode && currentState == COLLECTING && millis() - stateStartTime >= TONE_SETTLE_MS) toneAdd(i, x, micros());
    micWinSum[i] += x;
    if (x < micWinMin[i]) micWinMin[i] = x;
    if (x > micWinMax[i]) micWinMax[i] = x;
    hpY[i] = hpAlpha * (hpY[i] + x - hpPrevX[i]);   // filtr gornoprzepustowy
    hpPrevX[i] = x;
    if (hpY[i] < micWinFMin[i]) micWinFMin[i] = hpY[i];
    if (hpY[i] > micWinFMax[i]) micWinFMax[i] = hpY[i];
  }
  micWinCount++;
}

// Koniec okna 50 ms: glosnosc kazdego mikrofonu, a w czasie zbierania zapamietanie szczytu
void micFinishWindow() {
  if (micWinCount == 0) return;
  float dt = (micros() - micWinStartUs) / 1e6;
  if (dt > 0) {
    float rc  = 1.0 / (2.0 * PI * HP_CUTOFF_HZ);
    float dts = dt / micWinCount;
    hpAlpha = rc / (rc + dts);
  }
  bool over = false;
  for (int i = 0; i < 4; i++) {
    if (!MIC_CONNECTED[i]) { micLevel[i] = 0; continue; }
    float lvl = USE_FILTER ? (micWinFMax[i] - micWinFMin[i]) : (micWinMax[i] - micWinMin[i]);
    micLevel[i] = (int)(lvl * MIC_GAIN[i]);
    micDC[i] = (int)(micWinSum[i] / micWinCount);
    if (micLevel[i] > SOUND_THRESHOLD) over = true;
  }
  noiseAddWindow();   // statystyka szumu dla strony /noise

  static int diagN = 0;
  if (DIAG_SERIAL && ++diagN >= 5) {   // co 5 okien = ok. 250 ms
    diagN = 0;
    const char* st = currentState == COLLECTING ? "listen" : currentState == EXECUTING ? "motion" : "signal";
    Serial.printf("DIAG %-6s | lv L:%4d R:%4d F:%4d B:%4d | dc %4d %4d %4d %4d | n %ld\n", st,
                  micLevel[0], micLevel[1], micLevel[2], micLevel[3], micDC[0], micDC[1], micDC[2], micDC[3], micWinCount);
  }

  // szczyty zapisujemy tylko w czasie zbierania i dopoki nie sa zamrozone
  if (currentState != COLLECTING || soundLocked) return;
  if (FIRST_SOUND_ONLY && firstSoundAt != 0 && millis() - firstSoundAt >= FIRST_SOUND_MS) {
    soundLocked = true;   // minelo ok. 0,1 s od pierwszego dzwieku -> wynik zostaje
    return;
  }
  for (int i = 0; i < 4; i++) {
    if (MIC_CONNECTED[i] && micLevel[i] > maxValues[i]) maxValues[i] = micLevel[i];
  }
  if (over && firstSoundAt == 0) firstSoundAt = millis();
}

// ===== LOG SZUMU (strona http://192.168.4.1/noise) =====
// Dla kazdej fazy cyklu (SIGNAL / LISTEN / DRIVE) zapisuje max i srednia glosnosc kazdego mikrofonu
// z okien 50 ms. Ostatnie 60 faz w pamieci RAM (kasuje sie po resecie).
struct NoiseRec { int cycle; char phase; int n; int mx[4]; int avg[4]; };
NoiseRec noiseLog[60]; int noiseCount = 0, noiseHead = 0, noiseCycle = 0;
int nzMax[4] = {0, 0, 0, 0}; long nzSum[4] = {0, 0, 0, 0}; int nzN = 0;
int nzPrevState = -1;
void noisePush() {
  if (nzPrevState < 0 || nzN == 0) return;
  NoiseRec& rec = noiseLog[noiseHead];
  rec.cycle = noiseCycle;
  rec.phase = nzPrevState == SIGNAL ? 'S' : nzPrevState == COLLECTING ? 'L' : 'D';
  rec.n = nzN;
  for (int i = 0; i < 4; i++) { rec.mx[i] = nzMax[i]; rec.avg[i] = nzSum[i] / nzN; }
  noiseHead = (noiseHead + 1) % 60;
  if (noiseCount < 60) noiseCount++;
}
void noiseAddWindow() {
  if ((int)currentState != nzPrevState) {        // zmiana fazy -> zapisz poprzednia
    noisePush();
    if (currentState == SIGNAL) noiseCycle++;
    nzPrevState = currentState;
    for (int i = 0; i < 4; i++) { nzMax[i] = 0; nzSum[i] = 0; }
    nzN = 0;
  }
  for (int i = 0; i < 4; i++) { nzMax[i] = max(nzMax[i], micLevel[i]); nzSum[i] += micLevel[i]; }
  nzN++;
}
String noiseCsv() {
  String s = "cycle,phase,windows,maxL,maxR,maxF,maxB,avgL,avgR,avgF,avgB\n";
  for (int k = 0; k < noiseCount; k++) {
    NoiseRec& rec = noiseLog[(noiseHead - noiseCount + k + 60) % 60];
    s += String(rec.cycle) + "," + (rec.phase == 'S' ? "SIGNAL" : rec.phase == 'L' ? "LISTEN" : "DRIVE") + "," + rec.n;
    for (int i = 0; i < 4; i++) s += "," + String(rec.mx[i]);
    for (int i = 0; i < 4; i++) s += "," + String(rec.avg[i]);
    s += "\n";
  }
  return s;
}

void micUpdate() {
  for (int k = 0; k < 16; k++) micSample();
  if (micros() - micWinStartUs >= MIC_WINDOW_MS * 1000UL) {
    micFinishWindow();
    micResetWindow();
  }
}

void resetMaxValues() {
  for (int i = 0; i < 4; i++) {
    maxValues[i] = 0;
  }
  firstSoundAt = 0;
  soundLocked = false;
}

// HTML page (same as before)
// Strona SoundCar (widok 3D autka, po angielsku). Zrodlo: SOUNDCAR_UI/soundcar.html
const char index_html[] PROGMEM = R"rawliteral(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>SoundCar</title>
<style>
/* Układ: ekran jak w grze. Pasek faz, przełączniki widoku, stan autka, duża scena 3D.
   Odczyty mikrofonów albo krążą wokół sceny razem z obrotem autka, albo wiszą przy mikrofonach na autku.
   Świadomie jeden ciemny wygląd. Kolory kierunków = kolory ringu LED na autku. */
:root{
  color-scheme:dark;
  --bg:#05070A;
  --stage:#080B10;
  --glass:rgba(15,20,27,.84);
  --glass-2:rgba(255,255,255,.035);
  --glass-3:rgba(255,255,255,.08);
  --hud:rgba(6,9,13,.72);
  --line:rgba(255,255,255,.075);
  --line-2:rgba(255,255,255,.16);
  --fg:#EEF2F6;
  --mut:#8E9AA7;
  --dim:#5D6874;
  --brand:#76B900;
  --halo-a:rgba(118,185,0,.12);
  --halo-b:rgba(10,132,255,.10);
  --c-left:#FFD60A;
  --c-right:#0A80FF;
  --c-front:#81D600;
  --c-back:#FF4238;
  --c-signal:#EEF2F6;
  --c-listen:#7FB8FF;
  --c-drive:#76B900;
  --danger:#FF4238;
  --track:rgba(255,255,255,.08);
  --tick:rgba(255,255,255,.5);
  --font:-apple-system,BlinkMacSystemFont,"SF Pro Display","SF Pro Text","Segoe UI",Roboto,"Helvetica Neue",Arial,sans-serif;
  --mono:ui-monospace,"SF Mono",SFMono-Regular,Menlo,Consolas,"Liberation Mono",monospace;
  --r-xl:24px;
  --r-lg:18px;
  --r-md:12px;
}
*{box-sizing:border-box}
body{
  background:var(--bg);
  background-image:radial-gradient(900px 520px at 12% -10%,var(--halo-a),transparent 62%),radial-gradient(760px 560px at 100% -6%,var(--halo-b),transparent 60%);
  background-repeat:no-repeat;
  color:var(--fg);
  font-family:var(--font);
  -webkit-font-smoothing:antialiased;
  padding-left:max(16px,env(safe-area-inset-left,0px));
  padding-right:max(16px,env(safe-area-inset-right,0px));
  padding-block:14px 32px;
}
.wrap{max-width:1240px;margin:0 auto;display:grid;gap:12px}
button{font-family:var(--font)}
button:focus-visible{outline:2px solid var(--fg);outline-offset:2px}
.eyebrow{display:block;font-size:10.5px;letter-spacing:.14em;text-transform:uppercase;color:var(--mut);font-weight:650}

/* ---------- górny pasek ---------- */
.top{display:flex;align-items:center;justify-content:space-between;gap:12px 16px;flex-wrap:wrap}
.brand{display:flex;align-items:center;gap:12px;min-width:0}
.mark{width:38px;height:38px;border-radius:11px;background:var(--glass-3);border:1px solid var(--line);display:grid;place-items:center;flex:none}
.mark svg{width:24px;height:24px}
.brand h1{margin:0;font-size:21px;font-weight:700;letter-spacing:-.025em;line-height:1.1}
.brand p{margin:2px 0 0;color:var(--mut);font-size:12.5px}
.chips{display:flex;gap:8px;flex-wrap:wrap}
.chip{display:inline-flex;align-items:center;gap:7px;height:30px;padding:0 12px;border-radius:999px;background:var(--glass-2);border:1px solid var(--line);color:var(--fg);font:600 12px/1 var(--font);letter-spacing:.01em;white-space:nowrap}
.chip .k{color:var(--mut);font-weight:500}
.chip b{font-family:var(--mono);font-weight:600;font-variant-numeric:tabular-nums}
.chip .dot{width:7px;height:7px;border-radius:50%;background:var(--mut);flex:none}
.chip .dot.live{background:var(--brand);box-shadow:0 0 10px var(--brand)}
.chip .dot.bad{background:var(--danger);box-shadow:0 0 10px var(--danger)}
button.chip{cursor:pointer}
button.chip:disabled{cursor:default}
button.chip:not(:disabled):hover{border-color:var(--line-2)}

/* ---------- fazy cyklu ---------- */
.cycle{display:flex;gap:6px}
.seg{position:relative;flex:var(--w) 1 0;min-width:96px;height:42px;border-radius:var(--r-md);background:var(--glass-2);border:1px solid var(--line);overflow:hidden;display:flex;align-items:center;justify-content:space-between;gap:6px;padding:0 12px;color:var(--mut);font-size:11.5px;font-weight:650;letter-spacing:.09em;text-transform:uppercase}
.seg .fill{position:absolute;inset:0;transform-origin:left center;transform:scaleX(0);background:linear-gradient(90deg,transparent,var(--sc));opacity:.22}
.seg span,.seg b{position:relative;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.seg b{font:500 11.5px/1 var(--mono);letter-spacing:0;color:var(--dim);text-transform:none;flex:none}
.seg.on{color:var(--fg);border-color:var(--line-2)}
.seg.on b{color:var(--mut)}

/* ---------- przełączniki widoku ---------- */
.controls{display:flex;flex-wrap:wrap;align-items:center;gap:8px 12px}
.segctl{display:inline-flex;align-items:center;gap:2px;padding:3px;border-radius:999px;background:var(--glass-2);border:1px solid var(--line);max-width:100%}
.segctl .eyebrow{padding:0 8px 0 10px}
.segctl button{height:28px;padding:0 11px;border:0;border-radius:999px;background:transparent;color:var(--mut);font-size:12px;font-weight:600;cursor:pointer;white-space:nowrap}
.segctl button[aria-pressed="true"]{background:var(--glass-3);color:var(--fg);box-shadow:inset 0 0 0 1px var(--line-2)}
.ghost{height:34px;padding:0 12px;border-radius:999px;border:1px solid var(--line);background:transparent;color:var(--mut);font-size:12px;font-weight:600;cursor:pointer;white-space:nowrap}
.ghost:hover{border-color:var(--line-2);color:var(--fg)}
a.ghost{display:inline-flex;align-items:center;text-decoration:none}
.links{display:inline-flex;flex-wrap:wrap;gap:8px;margin-left:auto}

/* ---------- stan autka ---------- */
.status{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:8px}
.stat{min-width:0;padding:9px 12px;border-radius:14px;background:var(--glass-2);border:1px solid var(--line)}
.stat b{display:block;margin-top:3px;font-size:16px;font-weight:700;letter-spacing:-.01em;line-height:1.2;overflow-wrap:anywhere}
.stat .t{display:block;margin-top:2px;font:500 12px/1.2 var(--mono);color:var(--mut);font-variant-numeric:tabular-nums}
#phaseT{white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
#dirTxt{text-transform:uppercase;letter-spacing:.04em}
#dirTxt.none{color:var(--dim)}
#actTxt.warn{color:var(--danger)}

/* ---------- scena ---------- */
.stage{position:relative;border-radius:var(--r-xl);overflow:hidden;border:1px solid var(--line);background:var(--stage);aspect-ratio:1/1.06;width:100%;max-width:100%}
.stage canvas{position:absolute;inset:0;width:100%;height:100%;display:block}
@media (min-width:620px){.stage{aspect-ratio:4/3}}
@media (min-width:1000px){.stage{aspect-ratio:16/9}}
.layer{position:absolute;inset:0;pointer-events:none}

/* odczyty krążące wokół sceny */
.orb{--c:var(--fg);position:absolute;left:0;top:0;width:clamp(106px,16vw,178px);padding:9px 10px 10px;border-radius:14px;background:var(--hud);-webkit-backdrop-filter:blur(12px) saturate(140%);backdrop-filter:blur(12px) saturate(140%);border:1px solid var(--line);display:grid;gap:7px;pointer-events:auto;will-change:transform;transition:border-color .25s,box-shadow .25s}
.orb-h{display:flex;justify-content:space-between;align-items:center;gap:6px;min-width:0}
.orb-n{font-size:11px;font-weight:700;letter-spacing:.1em;text-transform:uppercase;color:var(--c);white-space:nowrap}
.orb-g{font:500 10px/1 var(--mono);color:var(--dim);white-space:nowrap}
.orb-v{display:flex;align-items:baseline;justify-content:space-between;gap:6px}
.orb-v b{font:600 21px/1 var(--mono);letter-spacing:-.02em;font-variant-numeric:tabular-nums}
.orb-v span{font:500 11px/1 var(--mono);color:var(--mut);white-space:nowrap}
.orb-v em{font-style:normal;color:var(--fg)}
.orb.win{border-color:var(--c);box-shadow:0 0 0 1px var(--line-2),0 10px 30px -10px var(--c)}
.orb.demo{cursor:pointer}

/* odczyty przy mikrofonach na autku */
.tag{--c:var(--fg);position:absolute;left:0;top:0;display:grid;gap:5px;min-width:98px;padding:6px 9px 7px;border-radius:12px;background:var(--hud);-webkit-backdrop-filter:blur(10px);backdrop-filter:blur(10px);border:1px solid var(--line);font:600 12px/1 var(--mono);white-space:nowrap;will-change:transform;transition:border-color .25s,box-shadow .25s}
.tag-r{display:flex;align-items:center;gap:6px}
.tag .tl{color:var(--c);font-weight:700}
.tag b{min-width:4ch;text-align:right;font-weight:600;font-variant-numeric:tabular-nums}
.tag .tb{position:relative;flex:1;min-width:24px;height:4px;border-radius:9px;background:var(--track);overflow:hidden}
.tag .tb i{position:absolute;inset:0;transform-origin:left center;transform:scaleX(0);background:var(--c)}
.tag-m{display:flex;justify-content:space-between;gap:8px;padding-top:5px;border-top:1px solid var(--line);font:500 10.5px/1 var(--mono);color:var(--mut)}
.tag-m em{font-style:normal;color:var(--fg);font-variant-numeric:tabular-nums}
.tag.top .tag-m span::before{content:"▲ ";color:var(--c)}
.tag.top .tag-m em{color:var(--c);font-weight:700}
.tag.win{border-color:var(--c);box-shadow:0 0 18px -4px var(--c)}
.orb.top .orb-v em{color:var(--c);font-weight:700}
.card.top .pkv .num{color:var(--c)}

/* paski głośności */
.meter{position:relative;height:8px;border-radius:99px;background:var(--track)}
.meter.sm{height:5px}
.meter .fill{position:absolute;inset:0;border-radius:inherit;transform-origin:left center;transform:scaleX(0);background:var(--c)}
.meter .thr{position:absolute;top:-3px;bottom:-3px;width:1px;background:var(--tick);left:14.65%}
.meter .peak{position:absolute;top:-4px;bottom:-4px;width:2px;margin-left:-1px;border-radius:2px;background:var(--fg);left:0}

/* karty pod sceną (widok „przy mikrofonach”) */
.cards{display:grid;gap:12px;grid-template-columns:repeat(2,minmax(0,1fr))}
@media (min-width:900px){.cards{grid-template-columns:repeat(4,minmax(0,1fr))}}
.card{--c:var(--fg);position:relative;min-width:0;border-radius:var(--r-lg);background:var(--glass);border:1px solid var(--line);padding:13px 14px 12px;display:grid;gap:10px;transition:border-color .25s,box-shadow .25s}
.card header{display:flex;align-items:center;gap:8px;min-width:0}
.ico{width:26px;height:26px;border-radius:8px;display:grid;place-items:center;flex:none;color:var(--c);background:var(--glass-3);background:color-mix(in srgb,var(--c) 16%,transparent)}
.ico svg{width:18px;height:18px}
.name{font-size:13.5px;font-weight:700;letter-spacing:.08em;text-transform:uppercase}
.gpio{margin-left:auto;font:500 11px/1 var(--mono);color:var(--dim);white-space:nowrap}
.vals{display:flex;align-items:flex-end;justify-content:space-between;gap:8px}
.vals > div{min-width:0}
.lbl{display:block;margin-bottom:5px;font-size:10px;letter-spacing:.14em;text-transform:uppercase;color:var(--dim);font-weight:650}
.num{display:block;font:600 28px/1 var(--mono);letter-spacing:-.02em;font-variant-numeric:tabular-nums}
.num.sm{font-size:16px;color:var(--mut)}
.pkv{text-align:right}
.toneui .pkv,.toneui .tag-m,.toneui .orb-v span,.toneui .meter .peak{display:none}
.cstate{min-height:14px;font-size:11.5px;font-weight:600;color:var(--c)}
.card.win{border-color:var(--c);border-color:color-mix(in srgb,var(--c) 70%,transparent);box-shadow:0 0 0 1px var(--line-2),0 14px 40px -14px var(--c);background-image:linear-gradient(180deg,color-mix(in srgb,var(--c) 13%,transparent),transparent 72%)}
.card.off,.orb.off,.tag.off{opacity:.45}
.card.demo{cursor:pointer;-webkit-tap-highlight-color:transparent}
.card.demo:hover{border-color:var(--line-2)}
.card:focus-visible,.orb:focus-visible{outline:2px solid var(--c);outline-offset:2px}
.tap{animation:tap .55s ease-out}
@keyframes tap{0%{box-shadow:0 0 0 0 var(--c)}100%{box-shadow:0 0 0 16px transparent}}

/* DEMO */
.demo-bar{display:flex;flex-wrap:wrap;align-items:center;gap:8px;padding:10px 12px;border-radius:14px;background:var(--glass-2);border:1px dashed var(--line-2)}
.demo-bar p{margin:0;flex:1 1 240px;min-width:0;color:var(--mut);font-size:12.5px;line-height:1.45}
.demo-bar p b{color:var(--fg)}
.tog{height:32px;padding:0 12px;border-radius:999px;border:1px solid var(--line);background:transparent;color:var(--mut);font-size:12px;font-weight:600;cursor:pointer;white-space:nowrap}
.tog[aria-pressed="true"]{background:var(--glass-3);border-color:var(--line-2);color:var(--fg)}
.tog[aria-pressed="true"]::before{content:"";display:inline-block;width:6px;height:6px;border-radius:50%;background:var(--brand);margin-right:7px;vertical-align:1px}
.tog.warn[aria-pressed="true"]::before{background:var(--danger)}

/* dół */
.foot{display:flex;flex-wrap:wrap;align-items:flex-start;justify-content:space-between;gap:12px 24px}
.hist-wrap{display:grid;gap:8px;min-width:0}
.hist{display:flex;flex-wrap:wrap;gap:6px;align-items:center;min-height:30px}
.hist i{--c:var(--mut);width:30px;height:30px;border-radius:9px;display:grid;place-items:center;font:700 12px/1 var(--mono);font-style:normal;color:var(--c);background:var(--glass-2);border:1px solid var(--line);border-color:color-mix(in srgb,var(--c) 45%,transparent)}
.hist i.none{color:var(--dim);border-color:var(--line)}
.hist i.ang{width:auto;padding:0 7px}
.hist-empty{color:var(--dim);font-size:12.5px}
.legend{margin:0;max-width:64ch;color:var(--mut);font-size:12px;line-height:1.5}

@media (max-width:460px){#cycChip{display:none}}
@media (max-width:420px){
  .stat{padding:8px 10px}
  .stat b{font-size:14px}
  .num{font-size:24px}
  .seg{padding:0 9px;letter-spacing:.06em}
  .orb{width:96px;padding:6px 8px 7px;gap:4px;border-radius:12px}
  .orb-n{font-size:10px}
  .orb-v b{font-size:16px}
  .orb-v span{font-size:10px}
  .orb-g{display:none}
}
@media (prefers-reduced-motion:reduce){
  .card,.orb,.tag{transition:none}
  .tap{animation:none}
}
</style>
</head>
<body>

<div class="wrap">
  <header class="top">
    <div class="brand">
      <div class="mark" aria-hidden="true">
        <svg viewBox="0 0 24 24"><rect x="5" y="6" width="9" height="13" rx="2.5" fill="var(--c-back)"/><path d="M17 9.2a4.5 4.5 0 0 1 0 6.6M19.4 6.8a8 8 0 0 1 0 11.4" fill="none" stroke="var(--brand)" stroke-width="1.8" stroke-linecap="round"/><circle cx="9.5" cy="12.5" r="1.6" fill="var(--fg)"/></svg>
      </div>
      <div>
        <h1>SoundCar</h1>
        <p>Car steered by sound direction · ESP32-S3</p>
      </div>
    </div>
    <div class="chips">
      <button class="chip" id="modeChip" type="button" disabled><i class="dot" id="modeDot"></i><span id="modeTxt">DEMO · simulated data</span></button>
      <span class="chip"><span class="k">Threshold</span><b id="thrTxt">450</b></span>
      <span class="chip" id="cycChip"><span class="k">Cycle</span><b id="cycTxt">8 s</b></span>
    </div>
  </header>

  <div class="cycle" aria-label="Car cycle phases">
    <div class="seg" id="seg-signal" style="--w:1;--sc:var(--c-signal)"><i class="fill"></i><span>Signal</span><b id="segd0">1 s</b></div>
    <div class="seg" id="seg-collect" style="--w:4;--sc:var(--c-listen)"><i class="fill"></i><span>Listening</span><b id="segd1">4 s</b></div>
    <div class="seg" id="seg-exec" style="--w:3;--sc:var(--c-drive)"><i class="fill"></i><span>Motion</span><b id="segd2">3 s</b></div>
  </div>

  <div class="controls">
    <div class="segctl" role="group" aria-label="Where to show microphone readings">
      <span class="eyebrow">Readings</span>
      <button type="button" data-lab="orbit" aria-pressed="true">Around the scene</button>
      <button type="button" data-lab="car" aria-pressed="false">At the microphones</button>
    </div>
    <div class="segctl" role="group" aria-label="Camera">
      <span class="eyebrow">Camera</span>
      <button type="button" data-cam="room" aria-pressed="true">Fixed</button>
      <button type="button" data-cam="chase" aria-pressed="false">Follow car</button>
    </div>
    <div class="segctl" role="group" aria-label="What the car listens for">
      <span class="eyebrow">Listen for</span>
      <button type="button" data-mode="clap" aria-pressed="true">Clap</button>
      <button type="button" data-mode="tone" aria-pressed="false">Tone 3 kHz</button>
      <button type="button" data-mode="phase" aria-pressed="false">Angle 440 Hz</button>
    </div>
    <div class="segctl" role="group" aria-label="Does the car drive">
      <span class="eyebrow">Car</span>
      <button type="button" data-stay="0" aria-pressed="true">Drive</button>
      <button type="button" data-stay="1" aria-pressed="false">Stay in place</button>
      <button type="button" data-stay="track" aria-pressed="false" title="Listens all the time and follows the sound live (tone modes)">Follow live</button>
      <button type="button" data-stay="chase" aria-pressed="false" title="Drives after a moving 440 Hz source">Chase</button>
    </div>
    <span class="eyebrow" id="toneTxt"></span>
    <button class="ghost" id="clearTrail" type="button">Clear trail</button>
    <span class="links"><a class="ghost" href="/settings">Drive settings</a><a class="ghost" href="/moves">Moves log</a></span>
  </div>

  <div class="status">
    <div class="stat"><span class="eyebrow">Phase</span><b id="phaseTxt">Signal</b><span class="t" id="phaseT">1.0 s left</span></div>
    <div class="stat"><span class="eyebrow">Sound from</span><b id="dirTxt" class="none">—</b><span class="t" id="dirSub"></span></div>
    <div class="stat"><span class="eyebrow">Car</span><b id="actTxt">About to listen</b></div>
  </div>

  <div class="stage">
    <canvas id="scene" role="img" aria-label="The car seen from behind and above. The lit quarter shows the side the sound comes from."></canvas>
    <div class="layer" id="orbit">
      <div class="orb" id="orb0" style="--c:var(--c-left)"><div class="orb-h"><span class="orb-n">Left</span><span class="orb-g">GPIO 1</span></div><div class="orb-v"><b id="ov0">0</b><span>max <em id="opk0">0</em></span></div><div class="meter sm"><i class="fill" id="omf0"></i><i class="thr"></i><i class="peak" id="omp0"></i></div></div>
      <div class="orb" id="orb1" style="--c:var(--c-right)"><div class="orb-h"><span class="orb-n">Right</span><span class="orb-g">GPIO 2</span></div><div class="orb-v"><b id="ov1">0</b><span>max <em id="opk1">0</em></span></div><div class="meter sm"><i class="fill" id="omf1"></i><i class="thr"></i><i class="peak" id="omp1"></i></div></div>
      <div class="orb" id="orb2" style="--c:var(--c-front)"><div class="orb-h"><span class="orb-n">Front</span><span class="orb-g">GPIO 4</span></div><div class="orb-v"><b id="ov2">0</b><span>max <em id="opk2">0</em></span></div><div class="meter sm"><i class="fill" id="omf2"></i><i class="thr"></i><i class="peak" id="omp2"></i></div></div>
      <div class="orb" id="orb3" style="--c:var(--c-back)"><div class="orb-h"><span class="orb-n">Back</span><span class="orb-g">GPIO 10</span></div><div class="orb-v"><b id="ov3">0</b><span>max <em id="opk3">0</em></span></div><div class="meter sm"><i class="fill" id="omf3"></i><i class="thr"></i><i class="peak" id="omp3"></i></div></div>
    </div>
    <div class="layer" id="tags" hidden>
      <div class="tag" id="tag0" style="--c:var(--c-left)"><div class="tag-r"><span class="tl">L</span><b id="tv0">0</b><i class="tb"><i id="tf0"></i></i></div><div class="tag-m"><span>max</span><em id="tm0">0</em></div></div>
      <div class="tag" id="tag1" style="--c:var(--c-right)"><div class="tag-r"><span class="tl">R</span><b id="tv1">0</b><i class="tb"><i id="tf1"></i></i></div><div class="tag-m"><span>max</span><em id="tm1">0</em></div></div>
      <div class="tag" id="tag2" style="--c:var(--c-front)"><div class="tag-r"><span class="tl">F</span><b id="tv2">0</b><i class="tb"><i id="tf2"></i></i></div><div class="tag-m"><span>max</span><em id="tm2">0</em></div></div>
      <div class="tag" id="tag3" style="--c:var(--c-back)"><div class="tag-r"><span class="tl">B</span><b id="tv3">0</b><i class="tb"><i id="tf3"></i></i></div><div class="tag-m"><span>max</span><em id="tm3">0</em></div></div>
    </div>
  </div>

  <section class="cards" id="cards" hidden>
    <article class="card" id="card-left" style="--c:var(--c-left)">
      <header><span class="ico"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M14.5 6.5 9 12l5.5 5.5"/></svg></span><span class="name">Left</span><span class="gpio">GPIO 1</span></header>
      <div class="vals"><div><span class="lbl">Now</span><span class="num" id="lv0">0</span></div><div class="pkv"><span class="lbl">Peak</span><span class="num sm" id="pk0">0</span></div></div>
      <div class="meter"><i class="fill" id="mf0"></i><i class="thr"></i><i class="peak" id="mp0"></i></div>
      <div class="cstate" id="cs0"></div>
    </article>
    <article class="card" id="card-right" style="--c:var(--c-right)">
      <header><span class="ico"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M9.5 6.5 15 12l-5.5 5.5"/></svg></span><span class="name">Right</span><span class="gpio">GPIO 2</span></header>
      <div class="vals"><div><span class="lbl">Now</span><span class="num" id="lv1">0</span></div><div class="pkv"><span class="lbl">Peak</span><span class="num sm" id="pk1">0</span></div></div>
      <div class="meter"><i class="fill" id="mf1"></i><i class="thr"></i><i class="peak" id="mp1"></i></div>
      <div class="cstate" id="cs1"></div>
    </article>
    <article class="card" id="card-up" style="--c:var(--c-front)">
      <header><span class="ico"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M6.5 14.5 12 9l5.5 5.5"/></svg></span><span class="name">Front</span><span class="gpio">GPIO 4</span></header>
      <div class="vals"><div><span class="lbl">Now</span><span class="num" id="lv2">0</span></div><div class="pkv"><span class="lbl">Peak</span><span class="num sm" id="pk2">0</span></div></div>
      <div class="meter"><i class="fill" id="mf2"></i><i class="thr"></i><i class="peak" id="mp2"></i></div>
      <div class="cstate" id="cs2"></div>
    </article>
    <article class="card" id="card-down" style="--c:var(--c-back)">
      <header><span class="ico"><svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M6.5 9.5 12 15l5.5-5.5"/></svg></span><span class="name">Back</span><span class="gpio">GPIO 10</span></header>
      <div class="vals"><div><span class="lbl">Now</span><span class="num" id="lv3">0</span></div><div class="pkv"><span class="lbl">Peak</span><span class="num sm" id="pk3">0</span></div></div>
      <div class="meter"><i class="fill" id="mf3"></i><i class="thr"></i><i class="peak" id="mp3"></i></div>
      <div class="cstate" id="cs3"></div>
    </article>
  </section>

  <div class="demo-bar" id="demoBar">
    <p><b>DEMO</b> · simulated data. Tap a direction reading to clap from that side.</p>
    <button class="tog" id="tAuto" type="button" aria-pressed="true">Random claps</button>
  </div>

  <footer class="foot">
    <div class="hist-wrap"><span class="eyebrow">Recent decisions</span><div class="hist" id="hist"></div></div>
    <p class="legend">Numbers are microphone loudness on the ADC scale 0–4095 (peak minus trough in a 50 ms window). “Max” and “Peak” are the highest value in the current listening window; the white mark on each bar is the threshold. The green line on the floor is the car’s driving trail.</p>
  </footer>
</div>

<script>
(() => {
'use strict';
const $ = id => document.getElementById(id);
const DEG = Math.PI / 180;
const clamp = (v, a, b) => (v < a ? a : v > b ? b : v);
const lerp = (a, b, t) => a + (b - a) * t;
const ease = t => (t < 0.5 ? 2 * t * t : 1 - Math.pow(-2 * t + 2, 2) / 2);
const rand = (a, b) => a + Math.random() * (b - a);
const wrapA = a => { while (a > Math.PI) a -= 2 * Math.PI; while (a < -Math.PI) a += 2 * Math.PI; return a; };
const hsla = (h, s, l, a) => 'hsla(' + h.toFixed(1) + ',' + s.toFixed(1) + '%,' + l.toFixed(1) + '%,' + clamp(a, 0, 1).toFixed(3) + ')';
const reduce = !!(window.matchMedia && window.matchMedia('(prefers-reduced-motion: reduce)').matches);
const fmtS = ms => (Math.max(0, ms) / 1000).toFixed(1) + ' s';
const store = {
  get(k) { try { return window.localStorage.getItem(k); } catch (e) { return null; } },
  set(k, v) { try { window.localStorage.setItem(k, v); } catch (e) { /* bez pamięci */ } }
};

/* ---------- parametry jak w AUTKO_SOUND.ino ---------- */
const DEF = { sig: 1000, col: 4000, exe: 3000, turn: 750 };
const THR = 450;       // próg głośności (szczyt)
const PROX_CM = 15;    // czujnik odległości: bliżej niż tyle = przeszkoda
const ALL = [1, 1, 1, 1];
// kolejność jak maxValues w ESP32: 0 lewy, 1 prawy, 2 przód, 3 tył
const DIRS = [
  { key: 'left',  label: 'Left',  short: 'L', rel: -90, h: 50,  s: 100, l: 52, led: 6,  css: 'var(--c-left)' },
  { key: 'right', label: 'Right', short: 'R', rel: 90,  h: 211, s: 100, l: 52, led: 18, css: 'var(--c-right)' },
  { key: 'up',    label: 'Front', short: 'F', rel: 0,   h: 84,  s: 100, l: 42, led: 12, css: 'var(--c-front)' },
  { key: 'down',  label: 'Back',  short: 'B', rel: 180, h: 3,   s: 100, l: 61, led: 0,  css: 'var(--c-back)' }
];
const KEY2I = { left: 0, right: 1, up: 2, down: 3 };
const idxOf = k => (Object.prototype.hasOwnProperty.call(KEY2I, k) ? KEY2I[k] : -1);
const keyOf = i => (i >= 0 ? DIRS[i].key : 'none');
const WHITE = { h: 0, s: 0, l: 100 };
const RED = { h: 3, s: 100, l: 58 };

// kat dzwieku (0 przod, 90 prawo) -> indeks mikrofonu 0 lewy, 1 prawy, 2 przod, 3 tyl
function angIdx(a) { return [2, 1, 3, 0][Math.round(((a % 360) + 360) % 360 / 90) % 4]; }
const TONE_MIN = 3, TONE_FULL = 20;   // amplituda tonu: ponizej 3 = cisza, 20 = pelny pasek
function toneUI() { return (S.tmode === 'tone' || S.tmode === 'phase') && !!S.ta; }
// kto teraz "slyszy dzwiek": klaskanie = najwyzszy szczyt, 3 kHz = najwieksza amplituda tonu, 440 Hz = mikrofon najblizej kata z fazy
function soundLeader() {
  if (S.tmode === 'phase') return S.ang >= 0 ? angIdx(S.ang) : -1;
  if (S.tmode === 'tone' && S.ta) return leader(S.ta, TONE_MIN, S.conn);
  return leader(S.pk, S.thr, S.conn);
}
function leader(pk, thr, conn) {
  let b = -1, bv = thr;
  for (let i = 0; i < 4; i++) if (conn[i] && pk[i] > bv) { bv = pk[i]; b = i; }
  return b;
}
function mixCol(a, b, k) { return { h: lerp(a.h, b.h, k), s: lerp(a.s, b.s, k), l: lerp(a.l, b.l, k) }; }
function moveFor(st, dir, t, turn) {
  if (st !== 'exec') return 'stop';
  if (dir === 'left') return t < turn ? 'turnL' : 'fwd';
  if (dir === 'right') return t < turn ? 'turnR' : 'fwd';
  if (dir === 'up') return 'fwd';
  if (dir === 'down') return 'back';
  return 'stop';
}

/* ---------- wspólny stan (z symulacji albo z ESP32) ---------- */
const S = { mode: 'demo', online: true, st: 'signal', t: 0, dur: DEF, lv: [0, 0, 0, 0], pk: [0, 0, 0, 0],
  conn: ALL, thr: THR, dir: 'none', move: 'stop', seq: 0, prox: [-1, -1], hist: [], histN: 0 };

function near(i) { return S.prox[i] >= 0 && S.prox[i] < PROX_CM; }
function applyObstacle() {
  if (S.move === 'fwd' && near(0)) S.move = 'blocked';
  if (S.move === 'back' && near(1)) S.move = 'blocked';
}

/* ---------- DEMO: ten sam cykl co w ESP32, na udawanych mikrofonach ---------- */
const sim = { st: 'signal', start: 0, pk: [0, 0, 0, 0], lv: [80, 80, 80, 80], winT: 0, clap: null, queue: -1,
  auto: true, obst: [false, false], seq: 0, execDir: 'none', hist: [], histN: 0 };

function simEnter(st, now) {
  sim.st = st; sim.start = now;
  if (st === 'collect') {
    sim.pk = [0, 0, 0, 0];
    if (sim.queue >= 0) { sim.clap = { i: sim.queue, t0: now + 350, A: rand(2800, 3400) }; sim.queue = -1; }
    else if (sim.auto && Math.random() < 0.82) sim.clap = { i: (Math.random() * 4) | 0, t0: now + rand(500, 3000), A: rand(2200, 3500) };
    else sim.clap = null;
  }
}
// jak mocno słyszy mikrofon i, gdy klaśnięcie jest od strony src (z krzyżem: ten sam > boczny > przeciwny)
function clapGain(src, i) {
  const d = Math.abs(wrapA((DIRS[i].rel - DIRS[src].rel) * DEG)) / DEG;
  return d < 1 ? 1 : d < 91 ? rand(0.33, 0.45) : rand(0.17, 0.25);
}
function simTick(now) {
  if (now - sim.winT >= 50) {                 // nowe okno 50 ms, jak w ESP32
    sim.winT = now;
    for (let i = 0; i < 4; i++) {
      let v = 68 + Math.random() * 42;
      if (sim.clap && now >= sim.clap.t0) {
        const e = Math.exp(-(now - sim.clap.t0) / 110);
        if (e > 0.01) v += sim.clap.A * clapGain(sim.clap.i, i) * e;
      }
      sim.lv[i] = Math.min(4095, Math.round(v));
      if (sim.st === 'collect' && sim.lv[i] > sim.pk[i]) sim.pk[i] = sim.lv[i];
    }
  }
  const t = now - sim.start;
  if (sim.st === 'signal' && t >= DEF.sig) simEnter('collect', now);
  else if (sim.st === 'collect' && t >= DEF.col) {
    const d = leader(sim.pk, THR, ALL);
    sim.hist.unshift({ dir: d, pk: sim.pk.slice() });
    if (sim.hist.length > 8) sim.hist.pop();
    sim.histN++;
    if (d >= 0) { sim.execDir = DIRS[d].key; sim.seq++; simEnter('exec', now); }
    else { sim.execDir = 'none'; simEnter('signal', now); }
  } else if (sim.st === 'exec' && t >= DEF.exe) simEnter('signal', now);

  S.st = sim.st; S.t = now - sim.start; S.dur = DEF; S.lv = sim.lv; S.pk = sim.pk; S.conn = ALL;
  S.thr = THR; S.seq = sim.seq; S.hist = sim.hist; S.histN = sim.histN; S.online = true;
  S.ang = -1; S.turnDeg = null; S.tmode = 'clap'; S.ta = null; S.stay = !!ui.stay; S.track = false;
  S.dir = S.st === 'collect' ? keyOf(leader(S.pk, THR, ALL)) : S.st === 'exec' ? sim.execDir : 'none';
  S.move = S.stay ? 'stop' : moveFor(S.st, S.dir, S.t, DEF.turn);
  S.prox = [sim.obst[0] ? 9 : -1, sim.obst[1] ? 9 : -1];
  applyObstacle();
}

/* ---------- LIVE: dane z ESP32 (/data co 100 ms) ---------- */
const live = { ever: false, busy: false, lastOk: 0, prevSt: null, stStart: 0, stLocal: 0,
  pk: [0, 0, 0, 0], lastPk: [0, 0, 0, 0], seq: 0, execDir: 'none', hist: [], histN: 0, cur: null, timer: 0 };

async function fetchData() {
  let ctrl = null, to = 0;
  try {
    if (window.AbortController) { ctrl = new AbortController(); to = setTimeout(() => ctrl.abort(), 900); }
    const r = await fetch('/data', { cache: 'no-store', signal: ctrl ? ctrl.signal : undefined });
    if (!r.ok) return null;
    if ((r.headers.get('content-type') || '').indexOf('json') < 0) return null;
    return await r.json();
  } catch (e) {
    return null;
  } finally {
    if (to) clearTimeout(to);
  }
}

function ingest(j, now) {
  let st, t, lv, pk, dir, conn = ALL, thr = THR, dur = DEF, prox = [-1, -1], move = null, ang = -1, turnDeg = null, tmode = 'clap', ta = null, stay = false, track = false, chase = false;
  if (typeof j.st === 'string') {               // nowy format (po wklejeniu strony do ESP32)
    st = j.st; t = +j.t || 0;
    lv = (j.lv || [0, 0, 0, 0]).map(Number); pk = (j.pk || [0, 0, 0, 0]).map(Number);
    if (j.conn) conn = j.conn.map(Number);
    if (j.thr) thr = +j.thr;
    if (j.dur && j.dur.length === 4) dur = { sig: +j.dur[0], col: +j.dur[1], exe: +j.dur[2], turn: +j.dur[3] };
    if (j.prox) prox = j.prox.map(Number);
    if (typeof j.move === 'string') move = j.move;
    dir = typeof j.dir === 'string' ? j.dir : 'none';
    if (typeof j.mode === 'string') {
      document.querySelectorAll('[data-mode]').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.mode === j.mode)));
      const tt = document.getElementById('toneTxt');
      if (tt) tt.textContent = j.mode === 'tone' && j.ta ? '3 kHz  L ' + j.ta[0] + '  R ' + j.ta[1] + '  F ' + j.ta[2] + '  B ' + j.ta[3]
        : j.mode === 'phase' && j.ta ? '440 Hz  ' + (+j.ang >= 0 ? 'angle ' + j.ang + '°' : 'no tone') + '  L ' + j.ta[0] + '  R ' + j.ta[1] + '  F ' + j.ta[2] + '  B ' + j.ta[3] : '';
      if (j.mode === 'phase') { ang = typeof j.ang === 'number' ? j.ang : -1; turnDeg = typeof j.turn === 'number' ? j.turn : null; }
      tmode = j.mode; ta = j.ta ? j.ta.map(Number) : null;
    }
    if (typeof j.stay === 'number') {
      stay = j.stay === 1; track = j.track === 1; chase = j.chase === 1;
      const sel = chase ? 'chase' : track ? 'track' : stay ? '1' : '0';
      document.querySelectorAll('[data-stay]').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.stay === sel)));
    }
  } else {                                      // obecny format: raw1..raw4, state, direction
    const s = String(j.state || '');
    st = /COLLECT/i.test(s) ? 'collect' : /EXECUT/i.test(s) ? 'exec' : 'signal';
    lv = [+j.raw1 || 0, +j.raw2 || 0, +j.raw3 || 0, +j.raw4 || 0];
    dir = typeof j.direction === 'string' ? j.direction : 'none';
    if (st !== live.prevSt) live.stStart = now;
    t = now - live.stStart;
    if (st === 'collect') {
      if (live.prevSt !== 'collect') live.pk = [0, 0, 0, 0];
      for (let i = 0; i < 4; i++) if (lv[i] > live.pk[i]) live.pk[i] = lv[i];
    }
    pk = live.pk;
  }
  if (live.prevSt === 'collect' && st !== 'collect') {    // koniec słuchania = decyzja
    const d = st === 'exec' ? idxOf(dir) : -1;
    const toneH = (tmode === 'tone' || tmode === 'phase') && ta;
    live.hist.unshift({ dir: tmode === 'phase' && ang >= 0 ? angIdx(ang) : d, pk: toneH ? ta.slice() : live.lastPk.slice(), ang: tmode === 'phase' && st === 'exec' ? ang : -1, tone: !!toneH });
    if (live.hist.length > 8) live.hist.pop();
    live.histN++;
    if (st === 'exec') { live.seq++; live.execDir = dir; }
  } else if (st === 'exec' && live.prevSt !== 'exec') { live.seq++; live.execDir = dir; }  // strona otwarta w trakcie jazdy
  if (st === 'collect') live.lastPk = pk.slice();
  live.prevSt = st;
  live.stLocal = now - t;
  live.cur = { st, lv, pk, conn, thr, dur, prox, move, ang, turnDeg, tmode, ta, stay, track, chase };
  live.lastOk = now;
}

function liveTick(now) {
  const c = live.cur;
  if (!c) return;
  S.st = c.st; S.t = now - live.stLocal; S.dur = c.dur; S.lv = c.lv; S.pk = c.pk; S.conn = c.conn; S.thr = c.thr;
  S.prox = c.prox; S.seq = live.seq; S.hist = live.hist; S.histN = live.histN;
  S.ang = c.ang; S.turnDeg = c.turnDeg; S.tmode = c.tmode; S.ta = c.ta; S.stay = c.stay || c.track; S.track = c.track; S.chase = c.chase;
  S.dir = S.st === 'collect' ? keyOf(soundLeader()) : S.st === 'exec' ? live.execDir : 'none';
  S.move = S.stay ? 'stop' : (c.move || moveFor(S.st, S.dir, S.t, S.dur.turn));
  applyObstacle();
  S.online = now - live.lastOk < 2500;
}

async function poll() {
  if (live.busy) return;
  live.busy = true;
  const j = await fetchData();
  if (j) ingest(j, performance.now());
  live.busy = false;
}

/* ---------- ruch autka i kamery ---------- */
const SPEED = 1.5;       // jednostki sceny na sekundę (autko ma ok. 2,6 jednostki długości)
const PIV = -0.62;       // środek między tylnymi kołami: wokół niego autko obraca się w miejscu
const car = { x: 0, z: 0, th: 0, v: 0, wl: 0, wr: 0, seq: -1, th0: 0, th1: 0, srcA: 0, fade: 0, lastA: 0, lastCol: WHITE };
const cam = { x: 0, z: 0, vx: 0, vz: 0, az: 0 };
let camMode = store.get('sc-cam') === 'chase' ? 'chase' : 'room';
let labMode = store.get('sc-lab2') === 'orbit' ? 'orbit' : 'car';

function updateCar(dt) {
  const ex = S.st === 'exec';
  if (ex && S.seq !== car.seq) {               // nowa decyzja kierunku
    car.seq = S.seq;
    const di = idxOf(S.dir);
    car.th0 = car.th;
    const exact = typeof S.turnDeg === 'number';             // tryb 440 Hz: obrót o dokładny kąt
    car.th1 = car.th + (exact ? S.turnDeg : S.dir === 'left' ? -90 : S.dir === 'right' ? 90 : 0) * DEG;
    car.srcA = car.th + (exact && S.ang >= 0 ? S.ang * DEG : di >= 0 ? DIRS[di].rel * DEG : 0);   // strona dźwięku w pokoju
  }
  if (ex && !S.stay && (S.dir === 'left' || S.dir === 'right')) {        // obrót w miejscu wokół tylnej osi
    const nth = lerp(car.th0, car.th1, ease(clamp(S.t / S.dur.turn, 0, 1)));
    const dth = nth - car.th;
    const px = car.x + PIV * Math.sin(car.th), pz = car.z + PIV * Math.cos(car.th);
    car.th = nth;
    car.x = px - PIV * Math.sin(car.th); car.z = pz - PIV * Math.cos(car.th);
    const spin = dth * 0.62 / 0.34;           // koła kręcą się w przeciwne strony
    car.wl += spin; car.wr -= spin;
  }
  const vt = S.move === 'fwd' ? SPEED : S.move === 'back' ? -SPEED : 0;
  car.v += (vt - car.v) * (1 - Math.exp(-dt / 0.16));
  car.x += Math.sin(car.th) * car.v * dt;
  car.z += Math.cos(car.th) * car.v * dt;
  car.wl += car.v * dt / 0.34; car.wr += car.v * dt / 0.34;
  if (!ex) car.fade = Math.max(0, car.fade - dt * 2.6);
  // kamera dogania autko z opóźnieniem: autko podjeżdża w stronę brzegu i wraca na środek
  if (reduce) { cam.x = car.x; cam.z = car.z; cam.vx = 0; cam.vz = 0; }
  else {
    const w = 1.7;
    cam.vx += (w * w * (car.x - cam.x) - 2 * w * cam.vx) * dt;
    cam.vz += (w * w * (car.z - cam.z) - 2 * w * cam.vz) * dt;
    cam.x += cam.vx * dt; cam.z += cam.vz * dt;
  }
  // „za autkiem”: poza jazdą kamera wraca za autko. „Stała”: kamera nie obraca się, autko zostaje obrócone
  if (camMode === 'chase' && !ex) cam.az += wrapA(car.th - cam.az) * (reduce ? 1 : 1 - Math.exp(-dt / 0.28));
}

/* ślad jazdy na podłodze */
const trail = [];
function stepTrail() {
  const last = trail[trail.length - 1];
  if (!last || Math.hypot(car.x - last[0], car.z - last[1]) > 0.08) {
    trail.push([car.x, car.z]);
    if (trail.length > 420) trail.shift();
  }
}

/* ---------- prosta scena 3D na canvasie ---------- */
const cv = $('scene'), ctx = cv.getContext('2d');
let W = 0, H = 0, DPR = 1, FOC = 1, CX = 0, CY = 0;
function resize() {
  const r = cv.getBoundingClientRect();
  DPR = Math.min(2, window.devicePixelRatio || 1);
  W = Math.max(1, Math.round(r.width * DPR)); H = Math.max(1, Math.round(r.height * DPR));
  if (cv.width !== W) cv.width = W;
  if (cv.height !== H) cv.height = H;
}
if (window.ResizeObserver) new ResizeObserver(resize).observe(cv); else window.addEventListener('resize', resize);
resize();

const ELEV = 38 * DEG, DIST = 8.6, FOV = 36 * DEG, NEAR = 0.25;   // kamera z tyłu, z góry
let camP = [0, 0, 0], camR = [1, 0, 0], camU = [0, 1, 0], camF = [0, 0, 1];
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
const norm = a => { const l = Math.hypot(a[0], a[1], a[2]) || 1; return [a[0] / l, a[1] / l, a[2] / l]; };
const LIGHT = norm([-0.45, 1, 0.35]);

function setupCam() {
  const cb = cam.az + Math.PI, ty = 0.55;
  camP = [cam.x + Math.sin(cb) * DIST * Math.cos(ELEV), ty + DIST * Math.sin(ELEV), cam.z + Math.cos(cb) * DIST * Math.cos(ELEV)];
  camF = norm([cam.x - camP[0], ty - camP[1], cam.z - camP[2]]);
  camR = norm(cross([0, 1, 0], camF));
  camU = cross(camF, camR);
  // na wąskim ekranie z odczytami wokół sceny autko trochę mniejsze, żeby karty go nie zasłaniały
  const zoom = labMode === 'orbit' && cv.clientWidth < 560 ? 0.78 : 1;
  FOC = (Math.min(W, H) * 0.5) / Math.tan(FOV / 2) * zoom;
  CX = W / 2; CY = H * 0.54;
}
function toCam(p) {
  const dx = p[0] - camP[0], dy = p[1] - camP[1], dz = p[2] - camP[2];
  return [dx * camR[0] + dy * camR[1] + dz * camR[2], dx * camU[0] + dy * camU[1] + dz * camU[2], dx * camF[0] + dy * camF[1] + dz * camF[2]];
}
function proj(c) { return [CX + c[0] / c[2] * FOC, CY - c[1] / c[2] * FOC]; }
function clipPoly(cs) {
  const out = [];
  for (let i = 0; i < cs.length; i++) {
    const a = cs[i], b = cs[(i + 1) % cs.length], ain = a[2] >= NEAR, bin = b[2] >= NEAR;
    if (ain) out.push(a);
    if (ain !== bin) { const t = (NEAR - a[2]) / (b[2] - a[2]); out.push([a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, NEAR]); }
  }
  return out;
}
function tracePoly(cs) {
  ctx.beginPath();
  for (let i = 0; i < cs.length; i++) { const p = proj(cs[i]); if (i) ctx.lineTo(p[0], p[1]); else ctx.moveTo(p[0], p[1]); }
  ctx.closePath();
}
function pathPoly(world) {
  const cs = clipPoly(world.map(toCam));
  if (cs.length < 3) return false;
  tracePoly(cs);
  return true;
}
function line3(a, b) {
  let ca = toCam(a), cb = toCam(b);
  if (ca[2] < NEAR && cb[2] < NEAR) return;
  if (ca[2] < NEAR) { const t = (NEAR - ca[2]) / (cb[2] - ca[2]); ca = [ca[0] + (cb[0] - ca[0]) * t, ca[1] + (cb[1] - ca[1]) * t, NEAR]; }
  else if (cb[2] < NEAR) { const t = (NEAR - cb[2]) / (ca[2] - cb[2]); cb = [cb[0] + (ca[0] - cb[0]) * t, cb[1] + (ca[1] - cb[1]) * t, NEAR]; }
  const p = proj(ca), q = proj(cb);
  ctx.moveTo(p[0], p[1]); ctx.lineTo(q[0], q[1]);
}
const gp = (cx, cz, r, a) => [cx + Math.sin(a) * r, 0.005, cz + Math.cos(a) * r];
function arcLine(cx, cz, r, a0, a1, n) {
  n = n || 16;
  let prev = gp(cx, cz, r, a0);
  for (let k = 1; k <= n; k++) { const p = gp(cx, cz, r, a0 + (a1 - a0) * k / n); line3(prev, p); prev = p; }
}
function wedgePath(cx, cz, a0, a1, r0, r1) {
  const n = Math.max(4, Math.ceil((a1 - a0) / (6 * DEG))), pts = [];
  for (let k = 0; k <= n; k++) pts.push(gp(cx, cz, r1, a0 + (a1 - a0) * k / n));
  for (let k = n; k >= 0; k--) pts.push(gp(cx, cz, r0, a0 + (a1 - a0) * k / n));
  return pathPoly(pts);
}

/* podłoga */
function drawGrid() {
  const R = 14, gx = Math.round(cam.x), gz = Math.round(cam.z);
  ctx.lineWidth = Math.max(1, DPR * 0.9);
  for (let pass = 0; pass < 2; pass++) {
    ctx.beginPath();
    for (let i = -R; i <= R; i++) {
      const X = gx + i, Z = gz + i;
      const mX = ((X % 5) + 5) % 5 === 0, mZ = ((Z % 5) + 5) % 5 === 0;
      if (mX === (pass === 1)) line3([X, 0, gz - R], [X, 0, gz + R]);
      if (mZ === (pass === 1)) line3([gx - R, 0, Z], [gx + R, 0, Z]);
    }
    ctx.strokeStyle = pass ? 'rgba(170,205,235,0.12)' : 'rgba(170,205,235,0.06)';
    ctx.stroke();
  }
}
function drawTrail() {
  const n = trail.length;
  if (n < 2) return;
  ctx.lineCap = 'round'; ctx.lineJoin = 'round'; ctx.lineWidth = 2.2 * DPR;
  const B = 10;
  for (let b = 0; b < B; b++) {
    const i0 = Math.floor(b * (n - 1) / B), i1 = Math.floor((b + 1) * (n - 1) / B);
    if (i1 <= i0) continue;
    ctx.beginPath();
    for (let i = i0 + 1; i <= i1; i++) line3([trail[i - 1][0], 0.004, trail[i - 1][1]], [trail[i][0], 0.004, trail[i][1]]);
    ctx.strokeStyle = 'rgba(129,214,0,' + (0.06 + 0.4 * (b + 1) / B).toFixed(3) + ')';
    ctx.stroke();
  }
}
/* okrąg wokół autka: 24 kreski = 24 diody ringu */
function drawRadarRing() {
  const R1 = 1.6;
  ctx.lineWidth = 1.1 * DPR;
  ctx.strokeStyle = 'rgba(200,222,245,0.15)';
  ctx.beginPath(); arcLine(car.x, car.z, R1, 0, 2 * Math.PI, 72); ctx.stroke();
  ctx.beginPath();
  for (let i = 0; i < 24; i++) {
    const a = car.th + (i - 12) * 15 * DEG;
    line3(gp(car.x, car.z, R1, a), gp(car.x, car.z, i === 12 ? 1.98 : i % 6 === 0 ? 1.82 : 1.71, a));
  }
  ctx.strokeStyle = 'rgba(200,222,245,0.3)'; ctx.stroke();
}
/* ćwiartka świetlna na podłodze */
function drawSector(cx, cz, a, half, r0, r1, col, alpha, now, pulses) {
  const K = 8;
  for (let k = 0; k < K; k++) {
    const ra = lerp(r0, r1, k / K), rb = lerp(r0, r1, (k + 1) / K);
    if (wedgePath(cx, cz, a - half, a + half, ra, rb)) {
      ctx.fillStyle = hsla(col.h, col.s, col.l, alpha * 0.3 * Math.pow(1 - k / K, 1.5));
      ctx.fill();
    }
  }
  if (half < Math.PI * 0.9) {
    ctx.beginPath();
    line3(gp(cx, cz, r0, a - half), gp(cx, cz, r1, a - half));
    line3(gp(cx, cz, r0, a + half), gp(cx, cz, r1, a + half));
    ctx.lineWidth = 1.2 * DPR; ctx.strokeStyle = hsla(col.h, col.s, Math.min(82, col.l + 15), 0.35 * alpha); ctx.stroke();
  }
  if (pulses) {
    for (let p = 0; p < 3; p++) {
      const ph = ((now / (reduce ? 2600 : 1200)) + p / 3) % 1;
      const r = lerp(r1, r0, ph);              // fale idą od strony dźwięku w stronę autka
      ctx.beginPath(); arcLine(cx, cz, r, a - half, a + half);
      ctx.lineWidth = 2 * DPR;
      ctx.strokeStyle = hsla(col.h, col.s, Math.min(86, col.l + 22), alpha * 0.85 * Math.sin(ph * Math.PI));
      ctx.stroke();
    }
  }
}
/* biały skaner, gdy autko słucha, a nic nie przekroczyło progu (jak kręciołek na ringu) */
function drawSweep(now) {
  const pos = (now / 60) % 24, lead = car.th + (pos - 12) * 15 * DEG;
  for (let k = 0; k < 10; k++) {
    const a1 = lead - k * 6 * DEG, a0 = a1 - 6 * DEG;
    if (wedgePath(car.x, car.z, a0, a1, 1.65, 3.0)) { ctx.fillStyle = hsla(0, 0, 100, 0.15 * (1 - k / 10)); ctx.fill(); }
  }
  ctx.beginPath(); line3(gp(car.x, car.z, 1.65, lead), gp(car.x, car.z, 3.0, lead));
  ctx.lineWidth = 1.5 * DPR; ctx.strokeStyle = 'rgba(255,255,255,0.35)'; ctx.stroke();
}
function drawBeam() {
  const ca = toCam(T([0, 0, 0.85])), cb = toCam(T([0, 0, 3.0]));
  if (ca[2] < NEAR || cb[2] < NEAR) return;
  const pa = proj(ca), pb = proj(cb), g = ctx.createLinearGradient(pa[0], pa[1], pb[0], pb[1]);
  g.addColorStop(0, 'rgba(210,230,255,0.11)'); g.addColorStop(1, 'rgba(210,230,255,0)');
  if (pathPoly([[-0.34, 0.006, 0.85], [0.34, 0.006, 0.85], [1.05, 0.006, 3.0], [-1.05, 0.006, 3.0]].map(T))) { ctx.fillStyle = g; ctx.fill(); }
}
function drawEffects(now) {
  ctx.globalCompositeOperation = 'lighter';
  drawBeam();
  if (S.st === 'signal') {
    const t = S.t;
    if (t < 250 || (t >= 500 && t < 750)) drawSector(car.x, car.z, 0, Math.PI, 1.65, 3.1, WHITE, 0.6, now, false);
    if (car.fade > 0) drawSector(car.x, car.z, car.lastA, 45 * DEG, 1.65, 3.6, car.lastCol, car.fade, now, false);
  } else if (S.st === 'collect') {
    const li = soundLeader();
    const relA = S.tmode === 'phase' && S.ang >= 0 ? S.ang * DEG : li >= 0 ? DIRS[li].rel * DEG : 0;   // 440 Hz: dokladny kat
    const k = toneUI() ? 0.85 : li >= 0 ? clamp(0.55 + (S.pk[li] - S.thr) / 3000, 0.55, 1) : 0;
    if (li >= 0) drawSector(car.x, car.z, car.th + relA, 45 * DEG, 1.65, 3.4, DIRS[li], k, now, true);
    else drawSweep(now);
  } else if (S.st === 'exec') {
    const di = S.tmode === 'phase' && S.ang >= 0 ? angIdx(S.ang) : idxOf(S.dir);
    if (di >= 0) {
      const turnsNow = !S.stay && (S.dir === 'left' || S.dir === 'right');
      const col = turnsNow ? mixCol(DIRS[di], DIRS[2], clamp(S.t / Math.max(S.dur.turn, 1), 0, 1)) : DIRS[di];
      drawSector(car.x, car.z, car.srcA, 45 * DEG, 1.65, 3.6, col, 1, now, true);
      car.lastA = car.srcA; car.lastCol = col; car.fade = 1;
    }
  }
  if (near(0) || near(1)) {                     // czujniki odległości: ćwiartka miga na czerwono
    const a = 0.55 + 0.45 * Math.sin(now / 1000 * 2 * Math.PI * 3);
    if (near(0)) drawSector(car.x, car.z, car.th, 45 * DEG, 1.65, 2.7, RED, a, now, false);
    if (near(1)) drawSector(car.x, car.z, car.th + Math.PI, 45 * DEG, 1.65, 2.7, RED, a, now, false);
  }
  ctx.globalCompositeOperation = 'source-over';
}

/* smuga powietrza za jadącym autkiem */
const parts = [];
function stepParts(dt) {
  const sp = Math.abs(car.v);
  if (!reduce && sp > 0.25) {
    const n = sp * dt * 30, sg = Math.sign(car.v);
    for (let k = 0; k < n; k++) {
      const side = Math.random() < 0.5 ? -1 : 1;
      const w = T([side * rand(0.45, 0.72), rand(0.12, 0.95), -sg * rand(1.0, 1.35)]);
      parts.push({ x: w[0], y: w[1], z: w[2], dx: -Math.sin(car.th) * sg, dz: -Math.cos(car.th) * sg, life: 0, max: rand(0.35, 0.75) });
    }
  }
  for (let i = parts.length - 1; i >= 0; i--) {
    const p = parts[i];
    p.life += dt;
    if (p.life > p.max) { parts.splice(i, 1); continue; }
    p.x += p.dx * 0.35 * dt; p.z += p.dz * 0.35 * dt;
  }
}
function drawParts() {
  if (!parts.length) return;
  ctx.globalCompositeOperation = 'lighter';
  ctx.lineCap = 'round';
  ctx.lineWidth = 1.4 * DPR;
  const sp = clamp(Math.abs(car.v) / SPEED, 0, 1);
  for (const p of parts) {
    const k = 1 - p.life / p.max, len = 0.25 + 0.9 * k * sp;
    ctx.beginPath(); line3([p.x, p.y, p.z], [p.x + p.dx * len, p.y, p.z + p.dz * len]);
    ctx.strokeStyle = 'rgba(160,220,255,' + (0.3 * k).toFixed(3) + ')';
    ctx.stroke();
  }
  ctx.globalCompositeOperation = 'source-over';
}

/* ---------- model autka ---------- */
let cth = 1, sth = 0;
const LZ = -0.09;   // środek pokrywy: tu jest ring i krzyż
function T(p) { return [car.x + p[0] * cth + p[2] * sth, p[1], car.z - p[0] * sth + p[2] * cth]; }
function TN(n) { return [n[0] * cth + n[2] * sth, n[1], -n[0] * sth + n[2] * cth]; }
function rotY(p, a, cx, cz) { const c = Math.cos(a), s = Math.sin(a), x = p[0] - cx, z = p[2] - cz; return [cx + x * c + z * s, p[1], cz - x * s + z * c]; }
function rotYn(n, a) { const c = Math.cos(a), s = Math.sin(a); return [n[0] * c + n[2] * s, n[1], -n[0] * s + n[2] * c]; }
function face(F, pts, n, rgb, kind, group, bias, css) {
  F.push({ pts: pts.map(T), n: TN(n), rgb, kind: kind || 'solid', group: group === undefined ? 2 : group, bias: bias || 0, css: css || null });
}
function box(F, x0, x1, y0, y1, z0, z1, rgb, yaw, cx, cz, group, noBottom) {
  const P = (x, y, z) => (yaw ? rotY([x, y, z], yaw, cx, cz) : [x, y, z]);
  const N = n => (yaw ? rotYn(n, yaw) : n);
  const a = P(x0, y0, z0), b = P(x1, y0, z0), c = P(x0, y1, z0), d = P(x1, y1, z0);
  const e = P(x0, y0, z1), f = P(x1, y0, z1), g = P(x0, y1, z1), h = P(x1, y1, z1);
  face(F, [c, g, h, d], N([0, 1, 0]), rgb, 'solid', group);
  if (!noBottom) face(F, [a, b, f, e], N([0, -1, 0]), rgb, 'solid', group);
  face(F, [e, f, h, g], N([0, 0, 1]), rgb, 'solid', group);
  face(F, [a, c, d, b], N([0, 0, -1]), rgb, 'solid', group);
  face(F, [b, d, h, f], N([1, 0, 0]), rgb, 'solid', group);
  face(F, [a, e, g, c], N([-1, 0, 0]), rgb, 'solid', group);
}
function stadium(hw, hl, y) {
  const pts = [], s = hl - hw, n = 12;
  for (let k = 0; k <= n; k++) { const a = -Math.PI / 2 + Math.PI * k / n; pts.push([hw * Math.sin(a), y, s + hw * Math.cos(a)]); }
  for (let k = 0; k <= n; k++) { const a = Math.PI / 2 + Math.PI * k / n; pts.push([hw * Math.sin(a), y, -s + hw * Math.cos(a)]); }
  return pts;
}
const TIRE = [30, 33, 39], RIM = [36, 122, 255], HUB = [20, 22, 27], SPOKE = [110, 175, 255];
const BODY = [214, 36, 44], LID = [188, 28, 38], METAL = [152, 162, 174], CAPS = [24, 24, 28];
const MOTOR = [226, 172, 34], SILVER = [176, 183, 192], PLATE = [126, 134, 146], PURPLE = [112, 62, 178], RINGPCB = [18, 20, 24];
function wheel(F, side, wz, ang) {
  const cx = side * 0.8, cy = 0.34, r = 0.34, hw = 0.13, N = 18, xo = cx + side * hw, xi = cx - side * hw;
  const P = (x, phi, rr) => [x, cy + rr * Math.cos(phi), wz + rr * Math.sin(phi)];
  const outer = [], inner = [];
  for (let k = 0; k < N; k++) {
    const p0 = k / N * 2 * Math.PI, p1 = (k + 1) / N * 2 * Math.PI, pm = (p0 + p1) / 2;
    face(F, [P(xi, p0, r), P(xo, p0, r), P(xo, p1, r), P(xi, p1, r)], [0, Math.cos(pm), Math.sin(pm)], TIRE);
    outer.push(P(xo, p0, r)); inner.push(P(xi, p0, r));
  }
  face(F, outer, [side, 0, 0], TIRE);
  face(F, inner, [-side, 0, 0], TIRE);
  const rim = [];
  for (let k = 0; k < N; k++) rim.push(P(xo + side * 0.004, k / N * 2 * Math.PI, 0.235));
  face(F, rim, [side, 0, 0], RIM, 'solid', 2, -0.02);
  const xs = xo + side * 0.008;
  for (let j = 0; j < 5; j++) {
    const a = ang + j * 2 * Math.PI / 5, w = 0.028, ca = Math.cos(a), sa = Math.sin(a);
    const pr = (rr, off) => [xs, cy + rr * ca - off * sa, wz + rr * sa + off * ca];
    face(F, [pr(0.06, -w), pr(0.225, -w), pr(0.225, w), pr(0.06, w)], [side, 0, 0], SPOKE, 'solid', 2, -0.04);
  }
  const hub = [];
  for (let k = 0; k < 10; k++) hub.push(P(xo + side * 0.012, k / 10 * 2 * Math.PI, 0.07));
  face(F, hub, [side, 0, 0], HUB, 'solid', 2, -0.06);
}
// tunel (kapsuła) z kartonu wokół mikrofonu: małe pudełko otwarte na zewnątrz + rozchylony daszek,
// jak w prawdziwym autku; niewiele większe od płytki MAX4466
const KRAFT = [198, 160, 106], KRAFT_IN = [128, 98, 64];
function quad2(F, pts, rgb, yaw) {   // cienka ścianka widoczna z obu stron
  const P = pts.map(p => rotY(p, yaw, 0, LZ));
  const n = norm(cross([P[1][0] - P[0][0], P[1][1] - P[0][1], P[1][2] - P[0][2]], [P[2][0] - P[0][0], P[2][1] - P[0][1], P[2][2] - P[0][2]]));
  face(F, P, n, rgb, 'solid', 2);
  face(F, P.slice().reverse(), [-n[0], -n[1], -n[2]], rgb, 'solid', 2);
}
function pod(F, yaw) {
  // wariant B (28.11): wąskie pudełko i dłuższy, rozchylony lejek – jak mała tuba zbierająca dźwięk
  const z0 = LZ + 0.96, z1 = LZ + 1.09, z2 = LZ + 1.27;        // tył pudełka, wylot pudełka, koniec lejka
  const hx = 0.088, y0 = 1.05, y1 = 1.25;                      // pół szerokości, dół, góra pudełka
  const fx = 0.2, fy0 = 0.99, fy1 = 1.33;                      // rozchylenie lejka na końcu
  box(F, -hx - 0.01, -hx, y0, y1, z0, z1, KRAFT, yaw, 0, LZ, 2, true);          // lewa ścianka
  box(F, hx, hx + 0.01, y0, y1, z0, z1, KRAFT, yaw, 0, LZ, 2, true);            // prawa ścianka
  box(F, -hx - 0.01, hx + 0.01, y1, y1 + 0.01, z0, z1, KRAFT, yaw, 0, LZ, 2, true);   // sufit
  box(F, -hx - 0.01, hx + 0.01, y0 - 0.01, y0, z0, z1, KRAFT, yaw, 0, LZ, 2);         // podłoga
  box(F, -hx - 0.01, hx + 0.01, y0 - 0.01, y1 + 0.01, z0 - 0.01, z0, KRAFT_IN, yaw, 0, LZ, 2, true);  // tylna ścianka
  // lejek rozchylony na zewnątrz (4 płaty)
  quad2(F, [[-hx, y1, z1], [hx, y1, z1], [fx, fy1, z2], [-fx, fy1, z2]], KRAFT, yaw);
  quad2(F, [[-hx, y0, z1], [-fx, fy0, z2], [fx, fy0, z2], [hx, y0, z1]], KRAFT, yaw);
  quad2(F, [[-hx, y0, z1], [-hx, y1, z1], [-fx, fy1, z2], [-fx, fy0, z2]], KRAFT, yaw);
  quad2(F, [[hx, y0, z1], [fx, fy0, z2], [fx, fy1, z2], [hx, y1, z1]], KRAFT, yaw);
}
function buildCar(ring) {
  const F = [];
  // pod plexi: żółte silniki, srebrne mocowanie i białe kółko z przodu
  box(F, -0.62, -0.42, 0.18, 0.4, -0.86, -0.38, MOTOR, 0, 0, 0, 0);
  box(F, 0.42, 0.62, 0.18, 0.4, -0.86, -0.38, MOTOR, 0, 0, 0, 0);
  box(F, -0.1, 0.1, 0.22, 0.4, 0.9, 1.1, SILVER, 0, 0, 0, 0);
  const bc = T([0, 0.12, 1.0]);
  F.push({ kind: 'sphere', group: 0, bias: 0, pts: [bc], n: [0, 1, 0], c: bc, r: 0.12, rgb: null, css: null });
  // podstawa z plexi
  face(F, stadium(0.62, 1.3, 0.42), [0, 1, 0], [0, 0, 0], 'glass', 1);
  // koła z niebieskimi felgami (jak w prawdziwym autku)
  wheel(F, -1, -0.62, car.wl);
  wheel(F, 1, -0.62, car.wr);
  // czerwona obudowa zamiast kabli
  box(F, -0.55, 0.55, 0.44, 0.98, -0.98, 0.8, BODY, 0, 0, 0, 2, true);
  box(F, -0.58, 0.58, 0.98, 1.03, -1.01, 0.83, LID, 0, 0, 0, 2, true);
  // światła: przód biały, tył czerwony
  face(F, [[-0.36, 0.79, 0.803], [0.36, 0.79, 0.803], [0.36, 0.86, 0.803], [-0.36, 0.86, 0.803]], [0, 0, 1], [235, 244, 255], 'emit');
  face(F, [[0.36, 0.79, -0.983], [-0.36, 0.79, -0.983], [-0.36, 0.86, -0.983], [0.36, 0.86, -0.983]], [0, 0, -1], [255, 60, 56], 'emit');
  // ring LED: płytka + 24 diody (0 = tył, 6 = lewo, 12 = przód, 18 = prawo)
  const y = 1.062;
  const rp = (r, a) => [Math.sin(a) * r, y, LZ + Math.cos(a) * r];
  for (let i = 0; i < 24; i++) {
    const a0 = (i - 12.5) * 15 * DEG, a1 = (i - 11.5) * 15 * DEG;
    face(F, [rp(0.31, a0), rp(0.41, a0), rp(0.41, a1), rp(0.31, a1)], [0, 1, 0], RINGPCB, 'solid', 2, -0.5);
    const a = (i - 12) * 15 * DEG, c = rp(0.36, a), hs = 0.03;
    const q = (dx, dz) => rotY([c[0] + dx, y + 0.002, c[2] + dz], a, c[0], c[2]);
    const L = ring[i];
    face(F, [q(-hs, -hs), q(-hs, hs), q(hs, hs), q(hs, -hs)], [0, 1, 0], [52, 56, 64], 'led', 2, -0.6,
      L ? hsla(L.h, L.s, Math.min(92, L.l + 18 * L.v), 0.35 + 0.65 * L.v) : null);
  }
  // płaski szary krzyż z blachy na pokrywie (jak w prawdziwym autku), ramiona równej długości
  for (let i = 0; i < 4; i++) box(F, -0.12, 0.12, 1.03, 1.056, LZ, LZ + 1.0, PLATE, DIRS[i].rel * DEG, 0, LZ, 2, true);
  // końce ramion zagięte do góry, a na nich 4 fioletowe MAX4466: pionowo, mikrofonem na zewnątrz, w równej odległości od środka
  for (let i = 0; i < 4; i++) {
    const yaw = DIRS[i].rel * DEG;
    box(F, -0.08, 0.08, 1.03, 1.24, LZ + 0.974, LZ + 1.0, PLATE, yaw, 0, LZ, 2, true);
    box(F, -0.075, 0.075, 1.08, 1.22, LZ + 1.0, LZ + 1.018, PURPLE, yaw, 0, LZ, 2, true);
    box(F, -0.038, 0.038, 1.112, 1.188, LZ + 1.018, LZ + 1.062, CAPS, yaw, 0, LZ, 2, true);
    pod(F, yaw);
  }
  return F;
}
function shade(rgb, n) {
  let k = 0.36 + 0.64 * Math.max(0, dot(n, LIGHT));
  if (n[1] > 0.9) k += 0.05;
  return 'rgb(' + Math.min(255, (rgb[0] * k) | 0) + ',' + Math.min(255, (rgb[1] * k) | 0) + ',' + Math.min(255, (rgb[2] * k) | 0) + ')';
}
function drawFaces(F) {
  const list = [];
  for (const f of F) {
    if (f.kind === 'sphere') { const c = toCam(f.c); f.cs = [c]; f.depth = c[2] + f.bias; list.push(f); continue; }
    const cs = f.pts.map(toCam);
    let z = 0, cx = 0, cy = 0, cz = 0;
    for (let i = 0; i < cs.length; i++) { z += cs[i][2]; cx += f.pts[i][0]; cy += f.pts[i][1]; cz += f.pts[i][2]; }
    const n = cs.length;
    if (f.kind !== 'glass' && dot(f.n, [camP[0] - cx / n, camP[1] - cy / n, camP[2] - cz / n]) <= 0) continue;  // tył ściany
    f.depth = z / n + f.bias; f.cs = cs;
    list.push(f);
  }
  list.sort((a, b) => (a.group !== b.group ? a.group - b.group : b.depth - a.depth));
  ctx.lineJoin = 'round';
  for (const f of list) {
    if (f.kind === 'sphere') { drawSphere(f); continue; }
    const cs = clipPoly(f.cs);
    if (cs.length < 3) continue;
    tracePoly(cs);
    if (f.kind === 'glass') {
      ctx.fillStyle = 'rgba(150,195,240,0.10)'; ctx.fill();
      ctx.lineWidth = 1.2 * DPR; ctx.strokeStyle = 'rgba(190,225,255,0.45)'; ctx.stroke();
    } else if (f.kind === 'emit') {
      ctx.fillStyle = 'rgb(' + f.rgb[0] + ',' + f.rgb[1] + ',' + f.rgb[2] + ')'; ctx.fill();
    } else if (f.kind === 'led') {
      ctx.fillStyle = f.css || 'rgb(52,56,64)'; ctx.fill();
    } else {
      ctx.fillStyle = shade(f.rgb, f.n); ctx.fill();
      ctx.lineWidth = 0.7 * DPR; ctx.strokeStyle = 'rgba(255,255,255,0.07)'; ctx.stroke();
    }
  }
}
function drawSphere(f) {
  const c = f.cs[0];
  if (c[2] < NEAR) return;
  const s = proj(c), r = Math.max(1.5, f.r * FOC / c[2]);
  const g = ctx.createRadialGradient(s[0] - r * 0.35, s[1] - r * 0.4, r * 0.1, s[0], s[1], r);
  g.addColorStop(0, 'rgb(255,255,255)'); g.addColorStop(0.55, 'rgb(222,226,232)'); g.addColorStop(1, 'rgb(130,136,146)');
  ctx.beginPath(); ctx.arc(s[0], s[1], r, 0, 2 * Math.PI); ctx.fillStyle = g; ctx.fill();
}
function drawShadow() {
  ctx.fillStyle = 'rgba(0,0,0,0.13)';
  for (let k = 0; k < 5; k++) { const e = k * 0.07; if (pathPoly(stadium(0.84 + e, 1.36 + e, 0.004).map(T))) ctx.fill(); }
}
function glowAt(p, rWorld, col, a) {
  const c = toCam(p);
  if (c[2] < NEAR || a <= 0.01) return;
  const s = proj(c), r = Math.max(2, rWorld * FOC / c[2]);
  const g = ctx.createRadialGradient(s[0], s[1], 0, s[0], s[1], r);
  g.addColorStop(0, hsla(col.h, col.s, col.l, a)); g.addColorStop(1, hsla(col.h, col.s, col.l, 0));
  ctx.fillStyle = g; ctx.fillRect(s[0] - r, s[1] - r, 2 * r, 2 * r);
}
function micPoint(i) { return T(rotY([0, 1.15, LZ + 1.08], DIRS[i].rel * DEG, 0, LZ)); }
function drawGlows(ring) {
  ctx.globalCompositeOperation = 'lighter';
  for (let i = 0; i < 24; i++) {
    const L = ring[i];
    if (!L) continue;
    const a = (i - 12) * 15 * DEG;
    glowAt(T([Math.sin(a) * 0.36, 1.07, LZ + Math.cos(a) * 0.36]), 0.2, L, 0.55 * L.v);
  }
  glowAt(T([0, 0.83, 0.86]), 0.55, { h: 210, s: 60, l: 92 }, 0.3);
  glowAt(T([0, 0.83, -1.04]), 0.45, RED, 0.28);
  for (let i = 0; i < 4; i++) {                // mikrofon świeci, gdy słyszy
    if (!S.conn[i]) continue;
    const k = clamp((S.lv[i] - 160) / 2200, 0, 1);
    if (k <= 0.02) continue;
    glowAt(micPoint(i), 0.32, DIRS[i], 0.75 * k);
  }
  ctx.globalCompositeOperation = 'source-over';
}

/* ring LED: ta sama logika co w AUTKO_SOUND.ino */
const ringBuf = new Array(24);
function ringState(now) {
  const out = ringBuf;
  out.fill(null);
  const blob = (pos, col) => {
    for (let i = 0; i < 24; i++) {
      let d = Math.abs(i - pos);
      if (d > 12) d = 24 - d;
      const b = 1 - d / 2;
      if (b > 0) out[i] = { h: col.h, s: col.s, l: col.l, v: b };
    }
  };
  if ((near(0) || near(1)) && Math.sin(now / 1000 * 2 * Math.PI * 3) > 0) {
    if (near(0)) blob(12, RED);
    if (near(1)) blob(0, RED);
    return out;
  }
  const angLed = a => ((12 + a / 15) % 24 + 24) % 24;          // 440 Hz: dioda dokladnego kata (15 st. na diode)
  if (S.st === 'exec') {
    const ph = S.tmode === 'phase' && S.ang >= 0;
    const di = ph ? angIdx(S.ang) : idxOf(S.dir);
    if (di < 0) return out;
    const from = ph ? angLed(S.ang) : DIRS[di].led;
    if (S.stay) blob(from, DIRS[di]);                            // autko stoi: plamka zostaje na kierunku dzwieku
    else if (ph && typeof S.turnDeg === 'number') { const k = clamp(S.t / Math.max(S.dur.turn, 1), 0, 1); blob(12 + S.turnDeg / 15 * (1 - k), mixCol(DIRS[di], DIRS[2], k)); }
    else if (di < 2) { const k = clamp(S.t / S.dur.turn, 0, 1); blob(lerp(DIRS[di].led, 12, k), mixCol(DIRS[di], DIRS[2], k)); }
    else blob(DIRS[di].led, DIRS[di]);
    return out;
  }
  if (S.st === 'signal') {
    const t = S.t;
    if (t < 250 || (t >= 500 && t < 750)) for (let i = 0; i < 24; i++) out[i] = { h: 0, s: 0, l: 100, v: 1 };
    return out;
  }
  const li = soundLeader();
  if (li >= 0) blob(S.tmode === 'phase' && S.ang >= 0 ? angLed(S.ang) : DIRS[li].led, DIRS[li]);
  else {
    const pos = (now / 60) % 24;
    for (let i = 0; i < 24; i++) {
      let d = pos - i;
      if (d < 0) d += 24;
      const b = 1 - d / 5;
      if (b > 0) out[i] = { h: 0, s: 0, l: 100, v: b * 0.5 };
    }
  }
  return out;
}

function render(now) {
  if (W < 2 || H < 2) return;
  setupCam();
  ctx.globalCompositeOperation = 'source-over';
  ctx.fillStyle = '#080B10'; ctx.fillRect(0, 0, W, H);
  const cp = toCam([car.x, 0, car.z]);
  if (cp[2] > NEAR) {
    const s = proj(cp), r = Math.min(W, H) * 0.62, g = ctx.createRadialGradient(s[0], s[1], 0, s[0], s[1], r);
    g.addColorStop(0, 'rgba(120,165,210,0.09)'); g.addColorStop(1, 'rgba(120,165,210,0)');
    ctx.fillStyle = g; ctx.fillRect(0, 0, W, H);
  }
  drawGrid();
  const M = Math.max(W, H), vg = ctx.createRadialGradient(CX, CY, M * 0.2, CX, CY, M * 0.78);
  vg.addColorStop(0, 'rgba(5,7,10,0)'); vg.addColorStop(1, 'rgba(5,7,10,0.94)');
  ctx.fillStyle = vg; ctx.fillRect(0, 0, W, H);
  drawTrail();
  drawRadarRing();
  drawEffects(now);
  drawParts();
  drawShadow();
  const ring = ringState(now);
  drawFaces(buildCar(ring));
  drawGlows(ring);
}

/* ---------- interfejs ---------- */
const segEls = ['signal', 'collect', 'exec'].map(k => { const r = $('seg-' + k); return { root: r, fill: r.querySelector('.fill') }; });
const segD = [$('segd0'), $('segd1'), $('segd2')];
const cards = DIRS.map((d, i) => {
  const r = $('card-' + d.key);
  return { root: r, lv: $('lv' + i), pk: $('pk' + i), fill: $('mf' + i), peak: $('mp' + i), thr: r.querySelector('.thr'), st: $('cs' + i), lblNow: r.querySelector('.vals .lbl') };
});
const orbs = DIRS.map((d, i) => {
  const r = $('orb' + i);
  return { root: r, v: $('ov' + i), pk: $('opk' + i), fill: $('omf' + i), peak: $('omp' + i), thr: r.querySelector('.thr'), w: 140, h: 70 };
});
const tags = DIRS.map((d, i) => ({ root: $('tag' + i), v: $('tv' + i), m: $('tm' + i), fill: $('tf' + i), w: 100, h: 46 }));
const PHASE = { signal: 'Signal', collect: 'Listening', exec: 'Motion' };
const ui = { txtT: 0, histN: -1, thr: -1, durKey: '', lblNow: 'Now', stay: false };
function setTxt(el, s) { if (el.textContent !== s) el.textContent = s; }

function measureLabels() {
  orbs.forEach(o => { if (o.root.offsetWidth) { o.w = o.root.offsetWidth; o.h = o.root.offsetHeight; } });
  tags.forEach(t => { if (t.root.offsetWidth) { t.w = t.root.offsetWidth; t.h = t.root.offsetHeight; } });
}
if (window.ResizeObserver) new ResizeObserver(measureLabels).observe(cv); else window.addEventListener('resize', measureLabels);

// odczyty: wokół sceny (krążą razem z obrotem autka) albo przy mikrofonach na autku
function layoutLabels() {
  const w = cv.clientWidth, h = cv.clientHeight;
  if (!w || !h) return;
  const pc = toCam([car.x, 1.1, car.z]);
  if (pc[2] < NEAR) return;
  const sc = proj(pc);
  for (let i = 0; i < 4; i++) {
    if (labMode === 'orbit') {
      const a = car.th + DIRS[i].rel * DEG;
      const pd = toCam([car.x + Math.sin(a) * 1.6, 1.1, car.z + Math.cos(a) * 1.6]);
      if (pd[2] < NEAR) continue;
      const sd = proj(pd), phi = Math.atan2(sd[1] - sc[1], sd[0] - sc[0]);
      const o = orbs[i], rx = Math.max(0, w / 2 - o.w / 2 - 8), ry = Math.max(0, h / 2 - o.h / 2 - 8);
      const x = w / 2 + rx * Math.cos(phi) - o.w / 2, y = h / 2 + ry * Math.sin(phi) - o.h / 2;
      o.root.style.transform = 'translate(' + x.toFixed(1) + 'px,' + y.toFixed(1) + 'px)';
    } else {
      const m = toCam(micPoint(i));
      if (m[2] < NEAR) continue;
      const sm = proj(m);
      let dx = sm[0] - sc[0], dy = sm[1] - sc[1];
      const L = Math.hypot(dx, dy) || 1;
      dx /= L; dy /= L;
      const t = tags[i];
      // odsunięte od mikrofonu na zewnątrz, żeby go nie zasłaniać
      const x = clamp(sm[0] / DPR + dx * (t.w / 2 + 26), t.w / 2 + 6, w - t.w / 2 - 6);
      const y = clamp(sm[1] / DPR + dy * (t.h / 2 + 22), t.h / 2 + 6, h - t.h / 2 - 6);
      t.root.style.transform = 'translate(' + (x - t.w / 2).toFixed(1) + 'px,' + (y - t.h / 2).toFixed(1) + 'px)';
    }
  }
}

// kierunek dźwięku względem autka TERAZ: po obrocie dźwięk jest już z przodu (tak jak na ringu)
function activeDir() {
  if (S.st === 'collect') return soundLeader();
  if (S.st !== 'exec') return -1;
  const di = S.tmode === 'phase' && S.ang >= 0 ? angIdx(S.ang) : idxOf(S.dir);
  if (di < 0) return -1;
  if (S.stay) return di;                                   // autko stoi: dzwiek zostaje tam, skad przyszedl
  if (S.tmode === 'phase') return S.t >= S.dur.turn * 0.5 ? 2 : di;
  return di < 2 && S.t >= S.dur.turn * 0.5 ? 2 : di;
}
function dirSubText() {
  if (S.tmode === 'phase' && S.st === 'collect') return S.ang >= 0 ? 'at ' + Math.round(S.ang) + '°' : '';
  if (S.stay && S.st === 'exec') {
    if (S.tmode === 'phase' && S.ang >= 0) return 'at ' + Math.round(S.ang) + '°, car stays in place';
    return 'car stays in place';
  }
  if (S.st === 'exec' && typeof S.turnDeg === 'number' && S.ang >= 0) {   // tryb 440 Hz
    const a = Math.round(Math.abs(S.turnDeg));
    return a >= 10 && S.t < S.dur.turn ? 'turning ' + (S.turnDeg > 0 ? 'right ' : 'left ') + a + '°' : 'sound at ' + Math.round(S.ang) + '°';
  }
  if (S.st !== 'exec') return '';
  const di = idxOf(S.dir);
  if (di < 0) return '';
  if (di < 2) return S.t < S.dur.turn ? 'turning this way' : 'after the turn, was: ' + DIRS[di].label.toLowerCase();
  return di === 2 ? 'driving straight' : 'reversing this way';
}
function actionText() {
  if (S.move === 'blocked') return 'Obstacle, stop';
  if (S.st === 'signal') return 'About to listen';
  if (S.st === 'collect') {
    if (S.tmode === 'phase') return S.ang >= 0 ? 'Sound at ' + Math.round(S.ang) + '°' : 'Waiting for the 440 Hz tone';
    const li = soundLeader();
    if (S.tmode === 'tone') return li >= 0 ? 'Loudest tone: ' + DIRS[li].label.toLowerCase() : 'Waiting for the 3 kHz tone';
    return li >= 0 ? 'Loudest: ' + DIRS[li].label.toLowerCase() : 'Waiting for a clap';
  }
  if (S.stay && S.st === 'exec') {
    if (S.tmode === 'phase' && typeof S.turnDeg === 'number') return 'Stays in place (would turn ' + (S.turnDeg > 0 ? 'right ' : 'left ') + Math.abs(Math.round(S.turnDeg)) + '°)';
    return 'Stays in place';
  }
  switch (S.move) {
    case 'turnL': return 'Turning left';
    case 'turnR': return 'Turning right';
    case 'fwd': return 'Driving straight';
    case 'back': return 'Reversing';
    default: return 'Stop';
  }
}
function histHTML() {
  if (!S.hist.length) return '<span class="hist-empty">No decisions yet. Clap while the car is listening.</span>';
  return S.hist.map(h => {
    const tip = (h.tone ? 'tone ' : '') + 'L ' + h.pk[0] + ' · R ' + h.pk[1] + ' · F ' + h.pk[2] + ' · B ' + h.pk[3];
    if (h.dir >= 0 && h.ang >= 0)
      return '<i class="ang" style="--c:' + DIRS[h.dir].css + '" title="Sound at ' + Math.round(h.ang) + '°: ' + tip + '">' + Math.round(h.ang) + '°</i>';
    return h.dir >= 0
      ? '<i style="--c:' + DIRS[h.dir].css + '" title="' + DIRS[h.dir].label + ': ' + tip + '">' + DIRS[h.dir].short + '</i>'
      : '<i class="none" title="Heard nothing: ' + tip + '">–</i>';
  }).join('');
}
function updateUI(now) {
  const order = { signal: 0, collect: 1, exec: 2 }, cur = order[S.st];
  const durs = [S.dur.sig, S.dur.col, S.dur.exe];
  for (let i = 0; i < 3; i++) {
    const k = i < cur ? 1 : i > cur ? 0 : clamp(S.t / durs[i], 0, 1);
    segEls[i].fill.style.transform = 'scaleX(' + k.toFixed(3) + ')';
    segEls[i].root.classList.toggle('on', i === cur);
  }
  const win = activeDir();
  const tu = toneUI();
  document.body.classList.toggle('toneui', tu);
  const pkShow = S.st === 'collect' || !S.hist.length ? S.pk : S.hist[0].pk;   // szczyty z bieżącego albo ostatniego słuchania
  const top = tu ? (S.st === 'collect' ? -1 : soundLeader()) : leader(pkShow, S.thr, S.conn);   // mikrofon, który słyszał najmocniej
  for (let i = 0; i < 4; i++) {
    const on = !!S.conn[i];
    const fl = 'scaleX(' + (on ? clamp(tu ? S.ta[i] / TONE_FULL : S.lv[i] / 4095, 0, 1) : 0).toFixed(3) + ')';
    const pl = (on ? clamp(pkShow[i] / 4095, 0, 1) * 100 : 0).toFixed(2) + '%';
    for (const el of [cards[i].root, orbs[i].root, tags[i].root]) {
      el.classList.toggle('win', i === win); el.classList.toggle('off', !on); el.classList.toggle('top', i === top);
    }
    cards[i].fill.style.transform = fl; cards[i].peak.style.left = pl;
    orbs[i].fill.style.transform = fl; orbs[i].peak.style.left = pl;
    tags[i].fill.style.transform = 'scaleX(' + (on ? clamp(tu ? S.ta[i] / TONE_FULL : S.lv[i] / 2500, 0, 1) : 0).toFixed(3) + ')';
  }
  if (now - ui.txtT < 90) return;
  ui.txtT = now;
  for (let i = 0; i < 4; i++) {
    const on = !!S.conn[i], lv = !on ? '—' : tu ? S.ta[i].toFixed(1) : String(Math.round(S.lv[i])), pk = on ? String(Math.round(pkShow[i])) : '—';
    setTxt(cards[i].lv, lv); setTxt(cards[i].pk, pk);
    setTxt(orbs[i].v, lv); setTxt(orbs[i].pk, pk);
    setTxt(tags[i].v, lv); setTxt(tags[i].m, pk);
    let st = '';
    if (!on) st = 'Not connected';
    else if (i === win) st = S.st === 'exec' ? (S.stay ? 'Sound came from here' : 'Car is driving this way') : S.tmode === 'phase' ? 'Closest to the sound' : 'Loudest';
    else if (i === top && S.st !== 'collect') st = S.tmode === 'phase' ? 'Sound came from here' : 'Loudest in the last listening';
    else if (S.mode === 'demo' && sim.queue === i) st = 'Will clap in the next listening';
    setTxt(cards[i].st, st);
  }
  setTxt($('phaseTxt'), S.track && S.st === 'collect' ? (S.chase ? 'Chasing the sound' : 'Following live') : PHASE[S.st]);
  setTxt($('phaseT'), S.track && S.st === 'collect' ? 'listening without a break' : fmtS(durs[cur] - S.t) + ' left');
  const dirEl = $('dirTxt');
  setTxt(dirEl, win >= 0 ? DIRS[win].label : '—');
  dirEl.classList.toggle('none', win < 0);
  dirEl.style.color = win >= 0 ? DIRS[win].css : '';
  setTxt($('dirSub'), dirSubText());
  const act = $('actTxt');
  setTxt(act, actionText());
  act.classList.toggle('warn', S.move === 'blocked');
  if (S.histN !== ui.histN) { ui.histN = S.histN; $('hist').innerHTML = histHTML(); }
  const lblNow = tu ? (S.tmode === 'phase' ? 'Tone 440 Hz' : 'Tone 3 kHz') : 'Now';
  if (lblNow !== ui.lblNow) {
    ui.lblNow = lblNow;
    cards.forEach(c => setTxt(c.lblNow, lblNow));
    const left = (tu ? TONE_MIN / TONE_FULL * 100 : clamp(S.thr / 4095, 0, 1) * 100).toFixed(2) + '%';
    cards.forEach(c => { c.thr.style.left = left; });
    orbs.forEach(o => { o.thr.style.left = left; });
    ui.thr = -1;
  }
  if (S.thr !== ui.thr && !tu) {
    ui.thr = S.thr;
    setTxt($('thrTxt'), String(S.thr));
    const left = (clamp(S.thr / 4095, 0, 1) * 100).toFixed(2) + '%';
    cards.forEach(c => { c.thr.style.left = left; });
    orbs.forEach(o => { o.thr.style.left = left; });
  }
  const dk = durs.join('/');
  if (dk !== ui.durKey) {
    ui.durKey = dk;
    for (let i = 0; i < 3; i++) setTxt(segD[i], String(Math.round(durs[i] / 100) / 10) + ' s');
    setTxt($('cycTxt'), String(Math.round((durs[0] + durs[1] + durs[2]) / 100) / 10) + ' s');
    segEls.forEach((s, i) => { s.root.style.setProperty('--w', String(durs[i])); });
  }
  const dotEl = $('modeDot');
  if (S.mode === 'demo') {
    setTxt($('modeTxt'), live.ever ? 'DEMO · switch to LIVE' : 'DEMO · simulated data');
    dotEl.className = 'dot';
  } else if (S.online) {
    setTxt($('modeTxt'), 'LIVE · ESP32');
    dotEl.className = 'dot live';
  } else {
    setTxt($('modeTxt'), 'No connection to the car');
    dotEl.className = 'dot bad';
  }
}

function refreshMode() {
  const demo = S.mode === 'demo';
  $('demoBar').hidden = !demo;
  [...cards, ...orbs].forEach((c, n) => {
    const i = n % 4;
    c.root.classList.toggle('demo', demo);
    if (demo) { c.root.setAttribute('role', 'button'); c.root.tabIndex = 0; c.root.setAttribute('aria-label', 'Clap from: ' + DIRS[i].label); }
    else { c.root.removeAttribute('role'); c.root.removeAttribute('tabindex'); c.root.removeAttribute('aria-label'); }
  });
  $('modeChip').disabled = !live.ever;
  ui.histN = -1;
}
function setMode(m) {
  S.mode = m;
  if (m === 'demo') simEnter('signal', performance.now());
  refreshMode();
}
function setLab(m) {
  labMode = m;
  store.set('sc-lab2', m);
  document.querySelectorAll('[data-lab]').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.lab === m)));
  $('orbit').hidden = m !== 'orbit';
  $('tags').hidden = m !== 'car';
  $('cards').hidden = m === 'orbit';
  measureLabels();
}
function setCam(m) {
  camMode = m;
  store.set('sc-cam', m);
  document.querySelectorAll('[data-cam]').forEach(b => b.setAttribute('aria-pressed', String(b.dataset.cam === m)));
}
function demoClap(i, el) {
  if (S.mode !== 'demo') return;
  const now = performance.now();
  if (sim.st === 'collect') sim.clap = { i, t0: now, A: rand(2900, 3500) };
  else sim.queue = i;
  el.classList.remove('tap'); void el.offsetWidth; el.classList.add('tap');
}
[...cards, ...orbs].forEach((c, n) => {
  const i = n % 4;
  c.root.addEventListener('click', () => demoClap(i, c.root));
  c.root.addEventListener('keydown', e => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); demoClap(i, c.root); } });
});
document.querySelectorAll('[data-lab]').forEach(b => b.addEventListener('click', () => setLab(b.dataset.lab)));
document.querySelectorAll('[data-cam]').forEach(b => b.addEventListener('click', () => setCam(b.dataset.cam)));
document.querySelectorAll('[data-stay]').forEach(b => b.addEventListener('click', () => {
  const v = b.dataset.stay;
  ui.stay = v !== '0';
  document.querySelectorAll('[data-stay]').forEach(x => x.setAttribute('aria-pressed', String(x === b)));
  if (v === 'chase') fetch('/chase?on=1').catch(() => {});
  else if (v === 'track') fetch('/chase?on=0').then(() => fetch('/stay?on=1')).then(() => fetch('/track?on=1')).catch(() => {});
  else fetch('/chase?on=0').then(() => fetch('/track?on=0')).then(() => fetch('/stay?on=' + v)).catch(() => {});
}));
document.querySelectorAll('[data-mode]').forEach(b => b.addEventListener('click', () => {
  document.querySelectorAll('[data-mode]').forEach(x => x.setAttribute('aria-pressed', String(x === b)));
  fetch('/mode?m=' + b.dataset.mode).catch(() => {});
}));
$('clearTrail').addEventListener('click', () => { trail.length = 0; });
function tog(id, fn) {
  const b = $(id);
  b.addEventListener('click', () => { const v = b.getAttribute('aria-pressed') !== 'true'; b.setAttribute('aria-pressed', String(v)); fn(v); });
}
tog('tAuto', v => { sim.auto = v; });
$('modeChip').addEventListener('click', () => { if (live.ever) setMode(S.mode === 'live' ? 'demo' : 'live'); });

/* ---------- start ---------- */
let prevT = 0;
function frame(now) {
  const dt = prevT ? Math.min(0.05, Math.max(0, (now - prevT) / 1000)) : 0;
  prevT = now;
  if (S.mode === 'demo') simTick(now); else liveTick(now);
  updateCar(dt);
  cth = Math.cos(car.th); sth = Math.sin(car.th);
  stepTrail();
  stepParts(dt);
  render(now);
  layoutLabels();
  updateUI(now);
  requestAnimationFrame(frame);
}
async function probe() {
  const j = await fetchData();
  if (!j) return false;
  live.ever = true;
  ingest(j, performance.now());
  if (!live.timer) live.timer = setInterval(poll, 100);
  setMode('live');
  return true;
}
setLab(labMode);
setCam(camMode);
setMode('demo');
requestAnimationFrame(frame);
probe().then(ok => {
  if (ok) return;
  const id = setInterval(() => {
    if (live.ever) { clearInterval(id); return; }
    probe().then(o => { if (o) clearInterval(id); });
  }, 5000);
});
})();
</script>
</body>
</html>
)rawliteral";

void setup() {
  Serial.begin(115200);
  analogReadResolution(12);

  // initialise RGB LED
  strip.begin();
  strip.setBrightness(50);
  strip.show();

  // initialise LED ring
  ring.begin();
  ring.setBrightness(RING_BRIGHT);
  ring.clear();
  ring.show();

  loadSettings();   // moc, obrot, dystans – z pamieci ESP32 (strona /settings)

  // initialise motor pins
  pinMode(ENA, OUTPUT);
  pinMode(ENB, OUTPUT);
  pinMode(IN1, OUTPUT);
  pinMode(IN2, OUTPUT);
  pinMode(IN3, OUTPUT);
  pinMode(IN4, OUTPUT);
  // PWM 300 Hz zamiast domyslnego 1 kHz: plynniej, wiecej sily, i nie 1 kHz (ten ton slysza mikrofony)
  analogWrite(ENA, 0); analogWrite(ENB, 0);
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  analogWriteFrequency(ENA, PWM_FREQ); analogWriteFrequency(ENB, PWM_FREQ);
#else
  analogWriteFrequency(PWM_FREQ);
#endif
  stopMotors();
  // enkodery (kanal A)
  pinMode(ENC_L_PIN, INPUT_PULLUP);
  pinMode(ENC_R_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(ENC_L_PIN), encIsrL, RISING);
  attachInterrupt(digitalPinToInterrupt(ENC_R_PIN), encIsrR, RISING);

  // start WiFi
  WiFi.softAP(ssid, password);
  Serial.println("WiFi AP started");
  Serial.print("IP Address: ");
  Serial.println(WiFi.softAPIP());

  server.on("/", []() {
    server.send_P(200, "text/html; charset=utf-8", index_html);   // strona prosto z pamieci flash
  });

  // log szumu: http://192.168.4.1/noise (tabela + CSV do skopiowania), /noise?clear=1 kasuje
  // ustawienia jazdy: http://192.168.4.1/settings (zapis w pamieci ESP32) + testowe ruchy bez klaskania
  server.on("/settings", []() {
    String msg = "";
    if (server.hasArg("reset")) {
      drivePwm = DRIVE_PWM_DEF; turnPwm = TURN_PWM_DEF; turnPulses90 = TURN_PULSES_90_DEF;
      turnPulsesL90 = TURN_PULSES_L90_DEF; turnPulsesR180 = TURN_PULSES_R180_DEF; turnPulsesL180 = TURN_PULSES_L180_DEF;
      chaseStopAmp = 20.0f; chaseMinAmp = 6.0f; chaseBase = 210; chaseGain = 2.0f; chaseSpinDeg = 45.0f; chaseMemMs = 400;
      drivePulses = DRIVE_PULSES_DEF; turnBalance = TURN_BALANCE_DEF;
      saveSettings();
      msg = "Back to defaults.";
    } else if (server.hasArg("save")) {
      drivePwm     = constrain(server.arg("dpwm").toInt(), 100, 255);
      turnPwm      = constrain(server.arg("tpwm").toInt(), 100, 255);
      turnPulses90 = constrain(server.arg("t90").toInt(), 50, 1000);
      turnPulsesL90  = constrain(server.arg("tl90").toInt(), 50, 1000);
      turnPulsesR180 = constrain(server.arg("tr180").toInt(), 100, 2000);
      turnPulsesL180 = constrain(server.arg("tl180").toInt(), 100, 2000);
      if (server.hasArg("cstop")) chaseStopAmp = constrain(server.arg("cstop").toFloat(), 8.0f, 200.0f);
      if (server.hasArg("cmin"))  chaseMinAmp  = constrain(server.arg("cmin").toFloat(), 3.0f, 50.0f);
      if (server.hasArg("cbase")) chaseBase    = constrain(server.arg("cbase").toInt(), 100, 255);
      if (server.hasArg("cgain")) chaseGain    = constrain(server.arg("cgain").toFloat(), 0.2f, 10.0f);
      if (server.hasArg("cspin")) chaseSpinDeg = constrain(server.arg("cspin").toFloat(), 10.0f, 180.0f);
      if (server.hasArg("cmem"))  chaseMemMs   = constrain(server.arg("cmem").toInt(), 100, 3000);
      drivePulses  = constrain(server.arg("dpul").toInt(), 100, 4000);
      turnBalance  = server.hasArg("bal");
      saveSettings();
      msg = "Saved. The next move uses these values.";
    } else if (server.hasArg("test")) {
      String d = server.arg("test");
      if (currentState == EXECUTING) msg = "The car is moving now – wait a moment and press again.";
      else if (d == "l90" || d == "r90" || d == "l180" || d == "r180") {   // sam obrot, bez jazdy (kalibracja)
        float deg = (d == "l90" || d == "l180") ? -1.0f : 1.0f;
        deg *= (d == "l180" || d == "r180") ? 180.0f : 90.0f;
        resetMaxValues();
        testTurnOnly = true;
        turnByAngle(deg);
        currentState = EXECUTING;
        stateStartTime = millis();
        msg = "Test turn " + String((int)deg) + "° started (" + String(turnPulsesFor(deg > 0 ? 1 : -1, fabsf(deg))) + " pulses). Result in the Moves log.";
      }
      else if (d == "up" || d == "down" || d == "left" || d == "right") {
        resetMaxValues();
        lastDirection = d;
        executeDirection(d);
        currentState = EXECUTING;
        stateStartTime = millis();
        msg = "Test move started: " + d + ". Result appears in the Moves log.";
      }
    }
    String h = "<!doctype html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
      "<title>Drive settings</title><style>"
      "body{font-family:-apple-system,system-ui,sans-serif;background:#111318;color:#e8eaed;margin:0;padding:16px;max-width:760px}"
      "h2{margin:4px 0 4px}p{color:#9aa0a6;margin:6px 0}a{color:#8ab4f8}.msg{color:#81c995;font-weight:600}"
      ".card{background:#1b1e24;border-radius:12px;padding:14px 16px;margin:12px 0}"
      "label{display:grid;grid-template-columns:minmax(0,1fr) 110px;gap:4px 12px;align-items:center;padding:10px 0;border-bottom:1px solid #2b313b}"
      "label:last-of-type{border-bottom:0}label b{font-weight:600}label small{grid-column:1;color:#9aa0a6;font-size:13px}"
      "input[type=number]{font-size:16px;padding:8px;border-radius:8px;border:1px solid #3c4350;background:#0b0c0f;color:#e8eaed;width:110px;grid-row:1/3;grid-column:2}"
      "input[type=checkbox]{width:24px;height:24px;grid-row:1/3;grid-column:2;justify-self:end}"
      ".row{display:flex;flex-wrap:wrap;gap:8px;margin-top:12px}"
      "button{font-size:15px;padding:11px 16px;border-radius:9px;border:0;background:#2b313b;color:#e8eaed;cursor:pointer}"
      "button.go{background:#2e7d32}.grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:8px}"
      ".btn{display:block;text-align:center;font-size:15px;padding:12px 10px;border-radius:9px;background:#2b313b;color:#e8eaed;text-decoration:none}"
      "</style></head><body>"
      "<h2>Drive settings</h2><p><a href='/'>Back to car</a> · <a href='/moves'>Moves log</a></p>";
    if (msg.length()) h += "<p class='msg'>" + msg + "</p>";
    h += "<form class='card' method='get' action='/settings'><input type='hidden' name='save' value='1'>"
         "<label><b>Drive power</b><input type='number' name='dpwm' min='100' max='255' value='" + String(drivePwm) + "'>"
         "<small>PWM 100–255. 255 = full power. Starts softly, last 80 pulses at 200.</small></label>"
         "<label><b>Turn power</b><input type='number' name='tpwm' min='100' max='255' value='" + String(turnPwm) + "'>"
         "<small>PWM 100–255. The last 15 % of every turn runs at 200, so the angle stays the same.</small></label>"
         "<label><b>Right turn 90°</b><input type='number' name='t90' min='50' max='1000' value='" + String(turnPulses90) + "'>"
         "<small>Pulses per wheel. Calibrated 1 Dec: right 258 / 570, left 247 / 563. Turns short → raise it, too far → lower it.</small></label>"
         "<label><b>Right turn 180°</b><input type='number' name='tr180' min='100' max='2000' value='" + String(turnPulsesR180) + "'>"
         "<small>Turns between 90° and 180° use the line between these two values.</small></label>"
         "<label><b>Left turn 90°</b><input type='number' name='tl90' min='50' max='1000' value='" + String(turnPulsesL90) + "'>"
         "<small>Same for the left side (sound at 180–360°).</small></label>"
         "<label><b>Left turn 180°</b><input type='number' name='tl180' min='100' max='2000' value='" + String(turnPulsesL180) + "'>"
         "<small>Turns below 90° are proportional to the 90° value.</small></label>"
         "<p style='margin:14px 0 2px;color:#e8eaed;font-weight:600'>Chase mode (440 Hz)</p>"
         "<label><b>Chase: stop at tone level</b><input type='number' name='cstop' min='8' max='200' value='" + String(chaseStopAmp, 0) + "'>"
         "<small>In Chase mode the car stops when the loudest mic hears the 440 Hz tone this loud (about 10–15 at 0.5 m, 15–25 close to it). It starts again when the tone drops below 60 % of this.</small></label>"
         "<label><b>Chase: start at tone level</b><input type='number' step='0.5' name='cmin' min='3' max='50' value='" + String(chaseMinAmp, 1) + "'>"
         "<small>Below this the car stands still (silence gives 0.1–0.5, noise sometimes 3–5). Must be heard twice in a row.</small></label>"
         "<label><b>Chase: speed</b><input type='number' name='cbase' min='100' max='255' value='" + String(chaseBase) + "'>"
         "<small>PWM when the sound is straight ahead.</small></label>"
         "<label><b>Chase: steering strength</b><input type='number' step='0.1' name='cgain' min='0.2' max='10' value='" + String(chaseGain, 1) + "'>"
         "<small>Wheel difference per degree. 2 = sound at 30° → wheels differ by 60. Wobbles → lower, turns too lazily → higher.</small></label>"
         "<label><b>Chase: turn in place above</b><input type='number' name='cspin' min='10' max='180' value='" + String(chaseSpinDeg, 0) + "'>"
         "<small>Degrees. Sound further to the side than this → the car turns in place first.</small></label>"
         "<label><b>Chase: angle memory</b><input type='number' name='cmem' min='100' max='3000' value='" + String(chaseMemMs) + "'>"
         "<small>Milliseconds of sound used for the angle. Shorter = reacts faster but jumpier, longer = calmer but late.</small></label>"
         "<label><b>Drive distance</b><input type='number' name='dpul' min='100' max='4000' value='" + String(drivePulses) + "'>"
         "<small>Pulses. 500 = one wheel turn ≈ 20 cm, 1000 ≈ 40 cm.</small></label>"
         "<label><b>Help the slower wheel in turns</b><input type='checkbox' name='bal'" + String(turnBalance ? " checked" : "") + ">"
         "<small>Gives the stuck wheel more power. Never slows the other one.</small></label>"
         "<div class='row'><button class='go' type='submit'>Save</button>"
         "<button type='submit' name='reset' value='1' formnovalidate>Reset to defaults</button></div></form>";
    h += "<div class='card'><b>Test a move without clapping</b><p>Works when the car is not moving. Turn tests only turn (no driving after). Each test lands in the Moves log.</p>"
         "<div class='grid'>"
         "<a class='btn' href='/settings?test=l90'>&larr; Turn left 90°</a>"
         "<a class='btn' href='/settings?test=r90'>Turn right 90° &rarr;</a>"
         "<a class='btn' href='/settings?test=l180'>&larr; Turn left 180°</a>"
         "<a class='btn' href='/settings?test=r180'>Turn right 180° &rarr;</a>"
         "<a class='btn' href='/settings?test=up'>&uarr; Forward</a>"
         "<a class='btn' href='/settings?test=down'>&darr; Back</a>"
         "</div></div></body></html>";
    server.send(200, "text/html; charset=utf-8", h);
  });

  // log ruchow: http://192.168.4.1/moves
  server.on("/moves", []() {
    if (server.hasArg("clear")) { moveCount = 0; moveHead = 0; }
    String dcsv = "n,mode,L,R,F,B,direction,angle_deg,turn_deg,dRL_deg,dFB_deg\n", drows = "";
    for (int k = 0; k < decCount; k++) {
      DecRec& d = decLog[(decHead - decCount + k + 40) % 40];
      bool tone = d.mode != 'c';
      String line = String(d.n) + "," + (d.mode == 'p' ? "phase440" : tone ? "tone3k" : "clap");
      String cells = "";
      for (int i = 0; i < 4; i++) { String v = tone ? String(d.v[i], 1) : String((int)d.v[i]); line += "," + v; cells += "<td>" + v + "</td>"; }
      line += "," + String(d.dir);
      String angTxt = "–", turnTxt = "–";
      if (d.mode == 'p') {
        line += "," + String(d.ang, 0) + "," + String(d.turn, 0) + "," + String(d.dRL, 0) + "," + String(d.dFB, 0);
        if (d.ang >= 0) { angTxt = String(d.ang, 0) + "°"; turnTxt = String(d.turn, 0) + "°"; }
      } else line += ",,,,";
      dcsv += line + "\n";
      drows = "<tr><td>" + String(d.n) + "</td><td>" + (d.mode == 'p' ? "angle 440 Hz" : tone ? "tone 3 kHz" : "clap") + "</td>" + cells + "<td>" + String(d.dir) + "</td><td>" + angTxt + "</td><td>" + turnTxt + "</td></tr>" + drows;
    }
    String csv = "n,move,pwm,target,pulsesL,pulsesR,avg,time_ms,pulses_per_s,timeout,boosts\n";
    String rows = "";
    for (int k = 0; k < moveCount; k++) {
      MoveRec& m = moveLog[(moveHead - moveCount + k + 40) % 40];
      const char* nm = m.kind == 'R' ? "turn_right" : m.kind == 'L' ? "turn_left" : m.kind == 'F' ? "forward" : "backward";
      long avg = (m.L + m.R) / 2;
      long pps = m.ms ? avg * 1000L / (long)m.ms : 0;
      csv += String(m.n) + "," + nm + "," + m.pwm + "," + m.target + "," + m.L + "," + m.R + "," + avg + "," + m.ms + "," + pps + "," + (m.timeout ? 1 : 0) + "," + m.kicks + "\n";
      rows = "<tr" + String(m.timeout ? " class='bad'" : "") + "><td>" + m.n + "</td><td>" + nm + "</td><td>" + m.pwm + "</td><td>" + m.target + "</td><td>" + m.L + "</td><td>" + m.R +
             "</td><td>" + avg + "</td><td>" + m.ms + "</td><td>" + pps + "</td><td>" + (m.timeout ? "YES" : "–") + "</td><td>" + m.kicks + "</td></tr>" + rows;
    }
    String h = "<!doctype html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
               "<title>Moves log</title><style>body{font-family:-apple-system,sans-serif;background:#111318;color:#e8eaed;padding:14px}"
               "table{border-collapse:collapse;font-variant-numeric:tabular-nums}td,th{padding:4px 10px;border-bottom:1px solid #2b313b;text-align:right}"
               ".bad td{color:#f28b82}a{color:#8ab4f8}pre{background:#0b0c0f;padding:8px;user-select:all}</style></head><body>"
               "<h2>Moves log</h2><p>Every turn and drive: power, encoder pulses, time, speed, whether it hit the timeout, how many stall boosts. Refreshes every 3 s (pause it to copy). "
               "<a href='/moves?clear=1'>Clear</a> · <a href='/settings'>Drive settings</a> · <a href='/'>Back to car</a></p>" + String(JSC) +
               "<h3>Decisions</h3><p>What each mic heard (clap: peak-to-peak, tone: amplitude) and the chosen direction. Angle 440 Hz: sound angle from the phase (0 front, 90 right, 180 back, 270 left) and the turn (+ right, − left).</p>"
               "<table><tr><th>#</th><th>mode</th><th>L</th><th>R</th><th>F</th><th>B</th><th>direction</th><th>angle</th><th>turn</th></tr>" + drows + "</table>"
               "<h3>Moves</h3>"
               "<table><tr><th>#</th><th>move</th><th>pwm</th><th>target</th><th>L</th><th>R</th><th>avg</th><th>ms</th><th>pulses/s</th><th>timeout</th><th>boosts</th></tr>" + rows +
               "</table><pre id='csv'>" + dcsv + "\n" + csv + "</pre></body></html>";
    server.send(200, "text/html; charset=utf-8", h);
  });

  server.on("/noise", []() {
    if (server.hasArg("clear")) { noiseCount = 0; noiseHead = 0; }
    String csv = noiseCsv();
    String h = "<!doctype html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
               "<title>Noise log</title><style>body{font-family:-apple-system,sans-serif;background:#111318;color:#e8eaed;padding:14px}"
               "table{border-collapse:collapse;font-variant-numeric:tabular-nums}td,th{padding:4px 10px;border-bottom:1px solid #2b313b;text-align:right}"
               ".S{color:#fdd663}.L{color:#81c995}.D{color:#8ab4f8}a{color:#8ab4f8}pre{background:#0b0c0f;padding:8px;user-select:all}</style></head><body>"
               "<h2>Noise log</h2><p>Max and average loudness of each mic in every phase (50 ms windows, gained). Refreshes every 3 s (pause it to copy). "
               "<a href='/noise?clear=1'>Clear</a> · <a href='/settings'>Drive settings</a> · <a href='/moves'>Moves log</a> · <a href='/'>Back to car</a></p>" + String(JSC) + "<table><tr><th>cycle</th><th>phase</th><th>max L</th><th>R</th><th>F</th><th>B</th><th>avg L</th><th>R</th><th>F</th><th>B</th></tr>";
    for (int k = noiseCount - 1; k >= 0; k--) {
      NoiseRec& rec = noiseLog[(noiseHead - noiseCount + k + 60) % 60];
      const char* ph = rec.phase == 'S' ? "SIGNAL" : rec.phase == 'L' ? "LISTEN" : "DRIVE";
      h += "<tr class='" + String(rec.phase) + "'><td>" + rec.cycle + "</td><td>" + ph + "</td>";
      for (int i = 0; i < 4; i++) h += "<td>" + String(rec.mx[i]) + "</td>";
      for (int i = 0; i < 4; i++) h += "<td>" + String(rec.avg[i]) + "</td>";
      h += "</tr>";
    }
    h += "</table><pre id='csv'>" + csv + "</pre></body></html>";
    server.send(200, "text/html; charset=utf-8", h);
  });

  // tryb sluchania: /mode?m=clap | tone (3 kHz, najglosniejszy) | phase (440 Hz, kat z fazy) – przelacznik na stronie auta
  server.on("/mode", []() {
    if (server.hasArg("m")) { String m = server.arg("m"); toneMode = (m == "tone" || m == "phase"); phaseMode = (m == "phase"); saveSettings(); }
    server.send(200, "text/plain", toneMode ? (phaseMode ? "phase" : "tone") : "clap");
  });

  // autko stoi w miejscu (1) albo jezdzi (0): /stay?on=1 – przelacznik "Car: Drive / Stay" na stronie auta
  server.on("/stay", []() {
    if (server.hasArg("on")) { stayMode = server.arg("on") == "1"; saveSettings(); if (stayMode && currentState == EXECUTING) { turning = false; driveStop(); } }
    server.send(200, "text/plain", stayMode ? "1" : "0");
  });

  // Follow live: /track?on=1 – auto slucha bez przerwy i pokazuje kat na zywo, bez jazdy
  server.on("/track", []() {
    if (server.hasArg("on")) {
      bool on = server.arg("on") == "1";
      if (!on && trackMode && currentState == COLLECTING) { currentState = SIGNAL; stateStartTime = millis(); resetMaxValues(); }
      if (!on && chaseMode) { chaseMode = false; setMotorRaw(0, 0); }
      trackMode = on;
    }
    server.send(200, "text/plain", trackMode ? "1" : "0");
  });

  // Chase: /chase?on=1 – auto jedzie za zrodlem 440 Hz na biezaco (wlacza Angle 440 Hz + Follow live)
  server.on("/chase", []() {
    if (server.hasArg("on")) {
      bool on = server.arg("on") == "1";
      if (on) { toneMode = true; phaseMode = true; stayMode = false; trackMode = true; chaseMode = true; }
      else if (chaseMode) { chaseMode = false; trackMode = false; setMotorRaw(0, 0); if (currentState == COLLECTING) { currentState = SIGNAL; stateStartTime = millis(); resetMaxValues(); } }
    }
    server.send(200, "text/plain", chaseMode ? "1" : "0");
  });

  server.on("/data", []() {
    // format dla strony SoundCar:
    // {"st":"collect","t":1234,"lv":[L,R,F,B],"pk":[L,R,F,B],"conn":[1,1,1,1],"thr":450,"dir":"left","dur":[1000,4000,3000,750],"prox":[-1,-1]}
    const char* st = currentState == COLLECTING ? "collect" : currentState == EXECUTING ? "exec" : "signal";
    if (currentState == COLLECTING) {
      strip.setPixelColor(0, strip.Color(20, 20, 20));   // wbudowana dioda: slucha
      strip.show();
    }
    const int* pk = currentState == COLLECTING ? maxValues : lastPeaks;   // szczyty z biezacego albo ostatniego sluchania
    String json = "{\"st\":\"";
    json += st;
    json += "\",\"t\":" + String(millis() - stateStartTime);
    json += ",\"lv\":[" + String(micLevel[0]) + "," + String(micLevel[1]) + "," + String(micLevel[2]) + "," + String(micLevel[3]) + "]";
    json += ",\"pk\":[" + String(pk[0]) + "," + String(pk[1]) + "," + String(pk[2]) + "," + String(pk[3]) + "]";
    json += ",\"conn\":[" + String(MIC_CONNECTED[0] ? 1 : 0) + "," + String(MIC_CONNECTED[1] ? 1 : 0) + "," + String(MIC_CONNECTED[2] ? 1 : 0) + "," + String(MIC_CONNECTED[3] ? 1 : 0) + "]";
    json += ",\"thr\":" + String(SOUND_THRESHOLD);
    json += ",\"dir\":\"" + (currentState == EXECUTING ? lastDirection : String("none")) + "\"";
    // obrot o dokladny kat trwa proporcjonalnie dluzej/krocej (tylko do animacji na stronie)
    unsigned long turnEst = (toneMode && phaseMode && currentState == EXECUTING) ? (unsigned long)(TURN_EST_MS * fabsf(lastTurn) / 90.0f) : TURN_EST_MS;
    if (stayMode) json += ",\"dur\":[" + String(SIGNAL_DURATION) + "," + String(COLLECT_DURATION) + "," + String(STAY_SHOW_MS) + ",0]";
    else json += ",\"dur\":[" + String(SIGNAL_DURATION) + "," + String(COLLECT_DURATION) + "," + String(USE_ENCODERS ? TURN_EST_MS + DRIVE_EST_MS : EXECUTE_DURATION) + "," + String(USE_ENCODERS ? turnEst : TURN_DURATION) + "]";
    json += ",\"stay\":" + String(stayMode ? 1 : 0) + ",\"track\":" + String(trackMode ? 1 : 0) + ",\"chase\":" + String(chaseMode ? 1 : 0);
    json += ",\"mode\":\"" + String(toneMode ? (phaseMode ? "phase" : "tone") : "clap") + "\"";
    if (toneMode) {   // amplitudy tonu: na zywo w czasie sluchania, potem z ostatniej decyzji
      float ta[4];
      bool rdy = toneLiveReady();
      for (int i = 0; i < 4; i++) ta[i] = currentState == COLLECTING ? (rdy ? toneSolve(i) : 0.0f) : toneAmp[i];
      json += ",\"ta\":[" + String(ta[0], 1) + "," + String(ta[1], 1) + "," + String(ta[2], 1) + "," + String(ta[3], 1) + "]";
      if (phaseMode) {   // kat dzwieku: na zywo w czasie sluchania, potem z ostatniej decyzji; obrot tylko w czasie jazdy
        float a = lastAngle;
        if (currentState == COLLECTING) { float am[4], ph[4], dr, df; if (!rdy || !phaseAngle(am, ph, a, dr, df)) a = -1; }
        json += ",\"ang\":" + String(a, 0) + ",\"turn\":" + String(currentState == EXECUTING ? lastTurn : 0.0f, 0);
      }
    }
    json += ",\"prox\":[-1,-1]}";
    server.send(200, "application/json", json);
  });

  server.begin();
  Serial.println("Server started");
  Serial.println("Connect to WiFi: ESP32_Microfon, password: 12345678");
  Serial.println("Open browser and go to: 192.168.4.1");

  // przygotowanie odczytu mikrofonow
  for (int i = 0; i < 4; i++) {
    hpPrevX[i] = MIC_CONNECTED[i] ? analogRead(MIC_PINS[i]) : 0;
    hpY[i] = 0;
  }
  micResetWindow();

  currentState = SIGNAL;   // start od sygnalu, potem zbieranie
  stateStartTime = millis();
  resetMaxValues();
}

void loop() {
  micUpdate();            // ciagly odczyt mikrofonow
  server.handleClient();
  driveTick();            // jazda prosto z korekcja / obrot do zadanej liczby impulsow

  static unsigned long lastLive = 0;
  if (currentState == COLLECTING && toneMode && phaseMode) {
    if (!toneLiveReady()) { if (liveAngF >= 0 || lfCnt) liveReset(); }
    else if (millis() - lastLive >= 100) { lastLive = millis(); liveUpdate(); }
  }

  static unsigned long lastCheck = 0;
  if (millis() - lastCheck > 10) {
    lastCheck = millis();
    unsigned long now = millis();
    unsigned long elapsed = now - stateStartTime;

    if (trackMode && toneMode && currentState == COLLECTING) {   // Follow live: sluchanie bez konca
      static unsigned long lastDecay = 0, lastLog = 0;
      if (now - lastDecay >= 50) { lastDecay = now; toneDecay(chaseMode ? chaseDecayFromMem() : TRACK_DECAY); }
      static unsigned long lastChase = 0;
      if (chaseMode && phaseMode && now - lastChase >= 100) {
        lastChase = now;
        float a = liveAngF, mx = liveMx;                  // kat i amplituda po filtrze skokow
        bool ok = elapsed >= TONE_LIVE_MS && a >= 0;
        dMode = D_STOP;                                   // silnikami steruje poscig, nie driveTick
        static bool atSource = false; static int heard = 0;
        if (ok && mx >= chaseStopAmp) atSource = true;
        else if (atSource && (!ok || mx < 0.6f * chaseStopAmp)) atSource = false;
        heard = (ok && mx >= chaseMinAmp) ? min(heard + 1, 10) : 0;
        if (atSource || heard < 2) setMotorRaw(0, 0);
        else {
          float rel = a <= 180.0f ? a : a - 360.0f;        // + prawo, - lewo
          if (fabsf(rel) > chaseSpinDeg) { int p = rel > 0 ? turnPwm : -turnPwm; setMotorRaw(p, -p); }
          else {
            int d = (int)lroundf(chaseGain * rel);
            setMotorRaw(constrain(chaseBase + d, 0, 255), constrain(chaseBase - d, 0, 255));
          }
        }
      }
      if (elapsed >= TONE_LIVE_MS && now - lastLog >= TRACK_LOG_MS) {
        lastLog = now;
        float am[4], ph[4];
        if (phaseMode) {
          if (phaseAngle(am, ph, lastAngle, lastDRL, lastDFB)) {
            lastTurn = lastAngle <= 180.0f ? lastAngle : lastAngle - 360.0f;
            decPush('p', am, chaseMode ? "chase" : "track");
          }
        } else {
          for (int i = 0; i < 4; i++) am[i] = toneSolve(i);
          float mx = 0; for (int i = 0; i < 4; i++) mx = max(mx, am[i]);
          if (mx >= TONE_MIN) decPush('t', am, "track");
        }
      }
    }
    else if (currentState == COLLECTING && elapsed >= COLLECT_DURATION) {
      // koniec zbierania -> wybor kierunku
      lastDirection = toneMode ? (phaseMode ? phaseDirection() : toneDirection()) : getDirectionFromMax();
      for (int i = 0; i < 4; i++) lastPeaks[i] = maxValues[i];
      if (toneMode) {
        Serial.printf("Tone %u Hz  L:%.1f  R:%.1f  F:%.1f  B:%.1f", (unsigned)toneHzCur, toneAmp[0], toneAmp[1], toneAmp[2], toneAmp[3]);
        if (phaseMode) Serial.printf("  dRL:%.0f  dFB:%.0f  angle:%.0f  turn:%.0f", lastDRL, lastDFB, lastAngle, lastTurn);
        Serial.println();
        decPush(phaseMode ? 'p' : 't', toneAmp, lastDirection);
      } else {
        float pv[4] = {(float)maxValues[0], (float)maxValues[1], (float)maxValues[2], (float)maxValues[3]};
        decPush('c', pv, lastDirection);
      }
      Serial.printf("Peaks  L:%d  R:%d  F:%d  B:%d%s\n", maxValues[0], maxValues[1], maxValues[2], maxValues[3],
                    soundLocked ? "  (first sound)" : "");

      lastRed = map(maxValues[0], 0, 4095, 0, 255);
      lastGreen = map(maxValues[2], 0, 4095, 0, 255);
      lastBlue = map(maxValues[1], 0, 4095, 0, 255);
      resetMaxValues();

      Serial.print("Result - direction: ");
      Serial.println(lastDirection);

      if (lastDirection != "none") {
        executeDirection(lastDirection);
        currentState = EXECUTING;
      } else {
        Serial.println("Nothing heard, new cycle...");
        currentState = SIGNAL;
      }
      stateStartTime = now;
    }
    else if (currentState == SIGNAL && elapsed >= SIGNAL_DURATION) {
      // koniec sygnalu -> start zbierania
      currentState = COLLECTING;
      stateStartTime = now;
      resetMaxValues();
      toneReset();
      Serial.println(toneMode ? (phaseMode ? "Start collecting (tone 440 Hz, angle)..." : "Start collecting (tone 3 kHz)...") : "Start collecting...");
    }
    else if (currentState == EXECUTING) {
      // po obrocie (lewo/prawo) -> jazda prosto do konca czasu ruchu
      if (turning && dMode == D_STOP) {             // obrot skonczony (enkodery albo czas)
        turning = false;      // obrot skonczony, przelacz na jazde prosto tylko raz
        if (!testTurnOnly) forward();
      }
      // po czasie ruchu stop i sygnal przed nowym zbieraniem
      bool moveDone = (stayMode && !testTurnOnly) ? (elapsed >= STAY_SHOW_MS) : USE_ENCODERS ? (!turning && dMode == D_STOP) : (elapsed >= EXECUTE_DURATION);
      if (moveDone || elapsed >= turnTimeoutMs + DRIVE_TIMEOUT + 1000) {
        stopMotors();
        testTurnOnly = false;
        currentState = SIGNAL;
        stateStartTime = now;
        Serial.println("Execution finished, new cycle...");
      }
    }
  }

  updateRing();
}
