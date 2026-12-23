// ============================================================
//  ENC_TEST v3 – test enkoderow silnikow JGA25-370, podglad na stronie
//  v3: jazda prosto z korekcja z enkoderow (lagodny start) i obrot o zadana liczbe impulsow
//  Autko na pudelku, kola w powietrzu (albo na podlodze przy tescie jazdy).
//
//  Podlaczenie (wystarczy kanal A z kazdego silnika):
//    lewy silnik  (ENA 20, IN1 14, IN2 13) – zolty kabel enkodera (A) -> GPIO 5
//    prawy silnik (ENB 21, IN3 12, IN4 9)  – zolty kabel enkodera (A) -> GPIO 6
//    VCC enkoderow -> 3.3 V (NIE 5 V!),  GND enkoderow -> GND
//    zielone kable (kanal B) zostaja wolne i zaizolowane
//
//  WiFi: ESP32_EncTest, haslo 12345678, strona 192.168.4.1
//  Kazdy przejazd zapisuje probki co 100 ms do pamieci flash (LittleFS),
//  przycisk "Copy CSV" kopiuje wszystko, "Clear all" kasuje.
// ============================================================

#include <WiFi.h>
#include <WebServer.h>
#include <LittleFS.h>

const int ENA = 20, IN1 = 14, IN2 = 13;   // lewy
const int ENB = 21, IN3 = 12, IN4 = 9;    // prawy
const int ENC_L = 5, ENC_R = 6;
uint32_t pwmFreq = 300;           // Hz, zmieniane ze strony (pole "PWM freq")
void setPwmFreq(uint32_t f) {
  pwmFreq = f;
  analogWrite(ENA, 0); analogWrite(ENB, 0);
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  analogWriteFrequency(ENA, f); analogWriteFrequency(ENB, f);
#else
  analogWriteFrequency(f);
#endif
}

const char* ssid = "ESP32_EncTest";
const char* password = "12345678";
WebServer server(80);
const char* LOG = "/enc_v1.csv";   // ten sam plik co v2 – dane zostaja

volatile long cntL = 0, cntR = 0;
void IRAM_ATTR isrL() { cntL++; }
void IRAM_ATTR isrR() { cntR++; }

void motors(int l, int r) {   // -255..255, dodatnie = do przodu
  digitalWrite(IN1, l > 0);  digitalWrite(IN2, l < 0);
  digitalWrite(IN3, r < 0);  digitalWrite(IN4, r > 0);
  analogWrite(ENA, abs(l));  analogWrite(ENB, abs(r));
}

// ---------- przejazd (nieblokujacy) ----------
struct Step { int l, r; unsigned long ms; };
Step seq[8]; int seqLen = 0, seqIdx = 0;
bool running = false;
String testName = "";
int runId = 0;
unsigned long stepStart = 0, nextSample = 0;
long prevL = 0, prevR = 0;
bool coasting = false;               // po kroku 400 ms wybiegu, zeby kola staly
// tryb kroku: 0 = zwykly (stale PWM), 1 = prosto z korekcja enkoderow, 2 = obrot do celu (impulsy)
int seqMode[8]; long seqTarget[8];
const int PWM_START = 90;            // od tego PWM startuje lagodny rozruch
const unsigned long RAMP_MS = 300;   // czas rozpedzania
float KP = 4.0;                      // korekcja: PWM na kazdy impuls roznicy L-R (ustawiane ze strony)
const int CORR_MAX = 60;
unsigned long lastCtl = 0;
void brakeAll() {   // L298N: oba wejscia HIGH = hamowanie silnikiem
  digitalWrite(IN1, HIGH); digitalWrite(IN2, HIGH); digitalWrite(IN3, HIGH); digitalWrite(IN4, HIGH);
  analogWrite(ENA, 255); analogWrite(ENB, 255);
}
String lastSummary = "";

// wynik ostatniego kroku (do tabeli na stronie)
struct Res { int id; String test; int pwmL, pwmR; unsigned long ms; long L, R; };
Res results[40]; int nRes = 0;

int nextRunId() {
  int id = 0;
  File f = LittleFS.open(LOG, "r");
  if (f) { while (f.available()) { String s = f.readStringUntil('\n'); int c = s.indexOf(','); if (c > 0) id = max(id, (int)s.substring(0, c).toInt()); } f.close(); }
  return id + 1;
}
void logLine(const String& s) {
  File f = LittleFS.open(LOG, "a");
  if (f) { f.println(s); f.close(); }
}

void startStep() {
  noInterrupts(); cntL = cntR = 0; interrupts();
  prevL = prevR = 0;
  stepStart = millis(); nextSample = stepStart + 100;
  coasting = false;
  if (seqMode[seqIdx] == 1) motors(PWM_START, PWM_START);
  else motors(seq[seqIdx].l, seq[seqIdx].r);
}
// kroki dopisuje sie przez addStep(), potem startTest()
void addStep(int l, int r, unsigned long ms, int mode, long target) {
  if (seqLen < 8) { seq[seqLen].l = l; seq[seqLen].r = r; seq[seqLen].ms = ms; seqMode[seqLen] = mode; seqTarget[seqLen] = target; seqLen++; }
}
void startTest(const String& name) {
  if (running || seqLen == 0) return;
  seqIdx = 0; testName = name; running = true;
  runId = nextRunId();
  startStep();
}
void finishStep() {
  long L = cntL, R = cntR;
  if (nRes == 40) { for (int i = 1; i < 40; i++) results[i - 1] = results[i]; nRes--; }
  results[nRes++] = {runId, testName, seq[seqIdx].l, seq[seqIdx].r, seq[seqIdx].ms, L, R};
  // linia podsumowania: t_ms = -1
  logLine(String(runId) + "," + testName + "," + seq[seqIdx].l + "," + seq[seqIdx].r + ",-1,0,0," + L + "," + R);
  seqIdx++;
  if (seqIdx < seqLen) { runId++; startStep(); }
  else { running = false; seqLen = 0; }
}
void tickRun() {
  if (!running) return;
  unsigned long now = millis();
  if (!coasting) {
    if (now >= nextSample) {
      long a = cntL, b = cntR;
      logLine(String(runId) + "," + testName + "," + seq[seqIdx].l + "," + seq[seqIdx].r + "," +
              (now - stepStart) + "," + (a - prevL) + "," + (b - prevR) + "," + a + "," + b);
      prevL = a; prevR = b; nextSample += 100;
    }
    int m = seqMode[seqIdx];
    if (m == 1 && now - lastCtl >= 10) {          // prosto z korekcja
      lastCtl = now;
      float ramp = min(1.0f, (now - stepStart) / (float)RAMP_MS);
      int base = PWM_START + (seq[seqIdx].l - PWM_START) * ramp;
      long err = cntL - cntR;                      // lewy szybszy -> zwolnij lewy, przyspiesz prawy
      int corr = constrain((int)(KP * err), -CORR_MAX, CORR_MAX);
      motors(constrain(base - corr, 0, 255), constrain(base + corr, 0, 255));
    }
    bool done = now - stepStart >= seq[seqIdx].ms;            // czas (albo limit bezpieczenstwa przy obrocie)
    if (m == 2 && (cntL + cntR) / 2 >= seqTarget[seqIdx]) done = true;
    if (done) { if (m == 2) brakeAll(); else motors(0, 0); coasting = true; stepStart = now; }
  } else {
    if (now - stepStart >= 150) motors(0, 0);     // koniec hamowania
    if (now - stepStart >= 400) finishStep();
  }
}

// ---------- strona ----------
const char PAGE[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ENC TEST</title><style>
body{font-family:-apple-system,system-ui,sans-serif;background:#111318;color:#e8eaed;margin:0;padding:14px;max-width:900px;margin:auto}
h1{font-size:20px;margin:4px 0}.sub{color:#9aa0a6;font-size:13px;margin-bottom:12px}
.card{background:#1b1e24;border-radius:12px;padding:14px;margin-bottom:12px}
.big{display:flex;gap:12px}.big div{flex:1;background:#23272f;border-radius:10px;padding:12px;text-align:center}
.big b{display:block;font-size:34px;font-variant-numeric:tabular-nums}.big span{color:#9aa0a6;font-size:12px}
button{background:#2b313b;color:#e8eaed;border:0;border-radius:8px;padding:12px;font-size:15px;cursor:pointer;margin:3px 0}
button:hover{background:#363d49}.go{background:#2e7d32}.go:hover{background:#388e3c}.warn{background:#5c2b2b}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(170px,1fr));gap:8px}
input[type=range]{width:100%}table{width:100%;border-collapse:collapse;font-size:14px;font-variant-numeric:tabular-nums}
td,th{padding:6px 4px;border-bottom:1px solid #2b313b;text-align:right}th{color:#9aa0a6;font-weight:500}td:first-child,th:first-child,td:nth-child(2),th:nth-child(2){text-align:left}
.ok{color:#81c995}.bad{color:#f28b82}.mid{color:#fdd663}#st{color:#fdd663;margin-left:8px}
pre{background:#0b0c0f;padding:8px;border-radius:8px;max-height:160px;user-select:text;overflow:auto;font-size:11px}
</style></head><body>
<h1>ENC TEST</h1><div class="sub">Encoders JGA25-370 · left A → GPIO 5 · right A → GPIO 6 · <span id="nfo"></span></div>

<div class="card"><div class="big">
<div><span>LEFT pulses</span><b id="L">0</b><span id="Ls">0 /s</span></div>
<div><span>RIGHT pulses</span><b id="R">0</b><span id="Rs">0 /s</span></div>
</div><div style="margin-top:8px">Status: <span id="st">idle</span></div></div>

<div class="card">
<div>PWM: <b id="pv">170</b> (100–255)</div><input id="pwm" type="range" min="100" max="255" value="170" oninput="pv.textContent=this.value">
<div class="grid" style="margin-top:8px">
<button class="go" onclick="go('left')">Left only · 2 s</button>
<button class="go" onclick="go('right')">Right only · 2 s</button>
<button class="go" onclick="go('both')">Both forward · 3 s</button>
<button class="go" onclick="go('sweep')">Speed sweep 255→100</button>
<button class="go" onclick="go('turn')">Turn right in place · 0.75 s</button>
<button class="warn" onclick="go('stop')">STOP</button>
</div>
<div style="margin-top:12px"><b>With encoders</b> · straight uses the PWM above as top speed (soft start + left/right correction)</div>
<div style="margin:6px 0">Turn target: <input id="tg" type="number" value="255" style="width:80px;padding:6px;border-radius:6px;border:0"> pulses per wheel (≈ 90°) · PWM freq: <select id="fq" style="padding:6px;border-radius:6px"><option selected>300</option><option>1000</option><option>5000</option><option>10000</option><option>15000</option><option>20000</option></select> Hz · Correction KP: <input id="kp" type="number" step="0.5" value="4" style="width:60px;padding:6px;border-radius:6px;border:0"></div>
<div class="grid">
<button class="go" onclick="go('straight')">Straight 3 s · encoder</button>
<button class="go" onclick="go('tright')">Turn RIGHT to target</button>
<button class="go" onclick="go('tleft')">Turn LEFT to target</button>
</div></div>

<div class="card"><b>Pulses per wheel revolution</b>
<div class="sub" style="margin:6px 0">1) Reset · 2) turn ONE wheel by hand exactly 1 full turn (mark it with tape) · 3) Save.</div>
<div class="grid"><button onclick="go('reset')">1) Reset counters</button><button onclick="go('saverev')">3) Save as 1 revolution</button></div>
<div id="rev" class="sub"></div></div>

<div class="card"><b>Results</b><table id="tb"><thead><tr><th>#</th><th>test</th><th>PWM L/R</th><th>L</th><th>R</th><th>L/s</th><th>R/s</th><th>L−R</th></tr></thead><tbody></tbody></table></div>

<div class="card"><b>Data</b><div class="grid" style="margin-top:6px"><button onclick="cp()">Copy CSV</button><button class="warn" onclick="if(confirm('Delete all data?'))go('clear')">Clear all</button></div>
<pre id="csv"></pre></div>
<script>
const $=id=>document.getElementById(id);
function go(a){fetch('/cmd?a='+a+'&pwm='+$('pwm').value+'&tg='+$('tg').value+'&kp='+$('kp').value+'&f='+$('fq').value).then(r=>r.text()).then(t=>{if(t)$('st').textContent=t;load()})}
let pl=0,pr=0,pt=Date.now();
function live(){fetch('/live').then(r=>r.json()).then(d=>{const now=Date.now(),dt=(now-pt)/1000;
$('L').textContent=d.L;$('R').textContent=d.R;
if(dt>0){$('Ls').textContent=Math.max(0,Math.round((d.L-pl)/dt))+' /s';$('Rs').textContent=Math.max(0,Math.round((d.R-pr)/dt))+' /s'}
pl=d.L;pr=d.R;pt=now;$('st').textContent=d.st;$('nfo').textContent=d.lines+' log lines';
if(d.rev)$('rev').textContent='Saved: '+d.rev;}).catch(()=>{})}
function load(){fetch('/res').then(r=>r.json()).then(a=>{const b=$('tb').tBodies[0];b.innerHTML='';
a.slice().reverse().forEach(x=>{const s=x.ms/1000,d=(x.L+x.R)?200*(x.L-x.R)/(x.L+x.R):0,cl=Math.abs(d)<3?'ok':Math.abs(d)<8?'mid':'bad';
b.insertAdjacentHTML('beforeend',`<tr><td>${x.id}</td><td>${x.t}</td><td>${x.pl}/${x.pr}</td><td>${x.L}</td><td>${x.R}</td><td>${Math.round(x.L/s)}</td><td>${Math.round(x.R/s)}</td><td class="${x.t=='left'||x.t=='right'?'':cl}">${x.t=='left'||x.t=='right'?'–':d.toFixed(1)+' %'}</td></tr>`)})});
fetch('/csv').then(r=>r.text()).then(t=>$('csv').textContent=t)}
function cp(){const t=$('csv').textContent,a=document.createElement('textarea');a.value=t;a.style.position='fixed';a.style.opacity='0';document.body.appendChild(a);a.focus();a.select();let ok=false;try{ok=document.execCommand('copy')}catch(e){}a.remove();
if(ok){alert('Copied '+t.split('\n').length+' lines')}else{const r=document.createRange();r.selectNodeContents($('csv'));const s=getSelection();s.removeAllRanges();s.addRange(r);alert('Auto-copy blocked: the data is now selected, press Cmd+C')}}
setInterval(live,250);setInterval(()=>{if($('st').textContent!='idle')load()},1500);load();
</script></body></html>)HTML";

String revInfo = "";

void handleCmd() {
  String a = server.arg("a");
  int p = constrain(server.arg("pwm").toInt(), 100, 255);
  if (a == "stop") { motors(0, 0); running = false; server.send(200, "text/plain", "stopped"); return; }
  if (running) { server.send(200, "text/plain", "busy – wait"); return; }
  uint32_t f = server.arg("f").toInt();
  if (f >= 100 && f <= 25000 && f != pwmFreq) setPwmFreq(f);
  seqLen = 0;
  if (a == "left")  { addStep(p, 0, 2000, 0, 0); startTest("left"); }
  else if (a == "right") { addStep(0, p, 2000, 0, 0); startTest("right"); }
  else if (a == "both")  { addStep(p, p, 3000, 0, 0); startTest("both"); }
  else if (a == "turn")  { addStep(p, -p, 750, 0, 0); startTest("turn_right"); }
  else if (a == "straight") {
    KP = constrain(server.arg("kp").toFloat(), 0.0f, 20.0f);
    addStep(p, p, 3000, 1, 0); startTest("straight_enc_kp" + String(KP, 1) + "_f" + String(pwmFreq));
  }
  else if (a == "tright" || a == "tleft") {
    long tg = constrain(server.arg("tg").toInt(), 50, 3000);
    int d = (a == "tright") ? 1 : -1;
    addStep(d * p, -d * p, 2500, 2, tg);              // 2,5 s = limit bezpieczenstwa
    startTest(String(a == "tright" ? "turn_enc_R_" : "turn_enc_L_") + tg + "_f" + String(pwmFreq));
  }
  else if (a == "sweep") { addStep(255, 255, 2000, 0, 0); addStep(200, 200, 2000, 0, 0); addStep(160, 160, 2000, 0, 0); addStep(130, 130, 2000, 0, 0); addStep(100, 100, 2000, 0, 0); startTest("sweep"); }
  else if (a == "reset") { noInterrupts(); cntL = cntR = 0; interrupts(); }
  else if (a == "saverev") {
    long L = cntL, R = cntR;
    revInfo = "1 turn by hand: L=" + String(L) + "  R=" + String(R) + " pulses";
    int id = nextRunId();
    logLine(String(id) + ",rev_by_hand,0,0,-1,0,0," + L + "," + R);
  }
  else if (a == "clear") { LittleFS.remove(LOG); nRes = 0; logLine("run,test,pwmL,pwmR,t_ms,dL_100ms,dR_100ms,sumL,sumR"); }
  server.send(200, "text/plain", "");
}
int logLines() { int n = 0; File f = LittleFS.open(LOG, "r"); if (f) { while (f.available()) if (f.read() == '\n') n++; f.close(); } return n; }
int cachedLines = 0; unsigned long linesAt = 0;
void handleLive() {
  if (millis() - linesAt > 2000) { cachedLines = logLines(); linesAt = millis(); }
  String st = "idle";
  if (running) { st = "running: " + testName; if (seqLen > 1) st += " " + String(seqIdx + 1) + "/" + String(seqLen); }
  server.send(200, "application/json", "{\"L\":" + String((long)cntL) + ",\"R\":" + String((long)cntR) +
    ",\"st\":\"" + st + "\",\"lines\":" + cachedLines + ",\"rev\":\"" + revInfo + "\"}");
}
void handleRes() {
  String s = "[";
  for (int i = 0; i < nRes; i++) {
    Res& x = results[i];
    if (i) s += ",";
    s += "{\"id\":" + String(x.id) + ",\"t\":\"" + x.test + "\",\"pl\":" + x.pwmL + ",\"pr\":" + x.pwmR +
         ",\"ms\":" + x.ms + ",\"L\":" + x.L + ",\"R\":" + x.R + "}";
  }
  server.send(200, "application/json", s + "]");
}
void handleCsv() {
  File f = LittleFS.open(LOG, "r");
  if (!f) { server.send(200, "text/plain", ""); return; }
  server.streamFile(f, "text/plain"); f.close();
}

void setup() {
  Serial.begin(115200);
  pinMode(ENA, OUTPUT); pinMode(ENB, OUTPUT);
  pinMode(IN1, OUTPUT); pinMode(IN2, OUTPUT); pinMode(IN3, OUTPUT); pinMode(IN4, OUTPUT);
  // PWM 20 kHz zamiast domyslnego 1 kHz: bez piszczenia silnikow (i bez tonu 1 kHz, ktory slysza mikrofony)
  setPwmFreq(300);
  motors(0, 0);
  pinMode(ENC_L, INPUT_PULLUP); pinMode(ENC_R, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(ENC_L), isrL, RISING);
  attachInterrupt(digitalPinToInterrupt(ENC_R), isrR, RISING);
  LittleFS.begin(true);
  if (!LittleFS.exists(LOG)) logLine("run,test,pwmL,pwmR,t_ms,dL_100ms,dR_100ms,sumL,sumR");
  WiFi.softAP(ssid, password);
  server.on("/", [] { server.send_P(200, "text/html", PAGE); });
  server.on("/cmd", handleCmd);
  server.on("/live", handleLive);
  server.on("/res", handleRes);
  server.on("/csv", handleCsv);
  server.begin();
  Serial.println("ENC_TEST v2: WiFi ESP32_EncTest, 192.168.4.1");
}

void loop() {
  server.handleClient();
  tickRun();
}
