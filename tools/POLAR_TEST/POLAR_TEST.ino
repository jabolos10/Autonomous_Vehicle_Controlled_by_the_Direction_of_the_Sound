// ============================================================
//  POLAR_TEST – charakterystyki kierunkowe mikrofonow (autko nie jedzie)
//  Glosnik gra czysty ton (np. 1000 Hz). Glosnik stawiasz co 30 st. na okregu,
//  na stronie wybierasz kat i klikasz "Measure" (3 s).
//  Dla kazdego mikrofonu program dopasowuje sinusa o znanej czestotliwosci:
//    x(t) = a*sin(wt) + b*cos(wt) + c   (najmniejsze kwadraty)
//  -> amplituda A = sqrt(a^2+b^2), RMS tonu = A/sqrt(2), faza = atan2(b,a).
//  Kazda probka ma wlasny czas z micros(), wiec:
//   - przesuniecie miedzy kanalami (czytane po kolei) jest uwzglednione,
//   - dziala tez dla tonow powyzej polowy czestotliwosci probkowania (np. 3 kHz),
//     bo czestotliwosc jest znana.
//  Strona: WiFi ESP32_PolarTest, haslo 12345678, adres 192.168.4.1
//  Wyniki zapisuja sie we flashu (LittleFS), "Clear all" kasuje.
//  v2: tryb "Clap" (freq = 0) – peak-to-peak w oknach 50 ms jak w autku;
//      zapisuje p2p wszystkich mikrofonow z okna z najglosniejszym klasnieciem.
// ============================================================
#include <WiFi.h>
#include <WebServer.h>
#include <LittleFS.h>

const int NUM_MICS = 4;
const int   MIC_PINS[NUM_MICS]  = {1, 2, 4, 10};               // L, R, F, B (jak w autku)
const char* MIC_NAMES[NUM_MICS] = {"LEFT", "RIGHT", "FRONT", "BACK"};
const float MIC_GAIN[NUM_MICS]  = {1.22, 0.88, 0.98, 0.93};    // jak w AUTKO_SOUND (26.10)
const int MOTOR_PINS[6] = {20, 14, 13, 21, 12, 9};             // silniki wylaczone na sztywno

const char* ssid = "ESP32_PolarTest";
const char* password = "12345678";
WebServer server(80);

// ----- ustawienia pomiaru (z strony) -----
int curAngle = 0;          // kat glosnika: 0 = przed FRONT, 90 = przed RIGHT, 180 = BACK, 270 = LEFT
int curSetup = 1;          // 0 = bez kapsul, 1 = z kapsulami
float curFreq = 1000.0;    // Hz
const unsigned long MEASURE_MS = 3000;

// ----- wynik jednego pomiaru -----
struct Meas {
  uint16_t n;
  int16_t angle;
  uint8_t setup;
  float freq;
  float amp[NUM_MICS];     // amplituda tonu [jednostki ADC], juz z MIC_GAIN
  float ph[NUM_MICS];      // faza [stopnie]
  float rms[NUM_MICS];     // calkowite RMS sygnalu (bez DC), z MIC_GAIN – szum + ton
  float fs;                // probki/s na mikrofon
  float pk[NUM_MICS];      // p2p (z MIC_GAIN) w oknie 50 ms z najglosniejszym klasnieciem
};
const int LOG_MAX = 300;
Meas logBuf[LOG_MAX];
int logCount = 0;
uint16_t nextN = 1;
uint32_t logVersion = 0;
const char* LOG_FILE = "/polar_v2.bin";
bool fsOk = false;

// ----- stan pomiaru -----
bool measuring = false;
unsigned long measStart = 0, t0us = 0;
float dcEst[NUM_MICS];
// sumy do najmniejszych kwadratow (sygnal odjety od DC)
float Sss[NUM_MICS], Scc[NUM_MICS], Ssc[NUM_MICS], Ss[NUM_MICS], Sc[NUM_MICS];
float Sxs[NUM_MICS], Sxc[NUM_MICS], Sx[NUM_MICS], Sxx[NUM_MICS];
long  cnt = 0;
// klaskanie: okna 50 ms jak w AUTKO_SOUND
const unsigned long WIN_MS = 50;
unsigned long winStart = 0;
int wMin[NUM_MICS], wMax[NUM_MICS];
float bestPk[NUM_MICS], bestSum = -1;
void resetWin() { for (int i = 0; i < NUM_MICS; i++) { wMin[i] = 4095; wMax[i] = 0; } winStart = millis(); }
void closeWin() {
  float p[NUM_MICS], sum = 0;
  for (int i = 0; i < NUM_MICS; i++) { p[i] = (wMax[i] > wMin[i] ? wMax[i] - wMin[i] : 0) * MIC_GAIN[i]; sum += p[i]; }
  if (sum > bestSum) { bestSum = sum; for (int i = 0; i < NUM_MICS; i++) bestPk[i] = p[i]; }
  resetWin();
}

void stopMotors() {
  for (int k = 0; k < 6; k++) { pinMode(MOTOR_PINS[k], OUTPUT); digitalWrite(MOTOR_PINS[k], LOW); }
}

void estimateDC() {                        // 100 ms sredniej przed pomiarem
  long sum[NUM_MICS] = {0, 0, 0, 0};
  int k = 0;
  unsigned long s = millis();
  while (millis() - s < 100) {
    for (int i = 0; i < NUM_MICS; i++) sum[i] += analogRead(MIC_PINS[i]);
    k++;
  }
  for (int i = 0; i < NUM_MICS; i++) dcEst[i] = (float)sum[i] / k;
}

void startMeasure() {
  estimateDC();
  for (int i = 0; i < NUM_MICS; i++) Sss[i] = Scc[i] = Ssc[i] = Ss[i] = Sc[i] = Sxs[i] = Sxc[i] = Sx[i] = Sxx[i] = 0;
  cnt = 0;
  bestSum = -1; for (int i = 0; i < NUM_MICS; i++) bestPk[i] = 0;
  resetWin();
  t0us = micros();
  measStart = millis();
  measuring = true;
}

void sampleRound() {
  const float w = 2.0f * PI * curFreq;
  for (int i = 0; i < NUM_MICS; i++) {
    unsigned long tu = micros();
    int raw = analogRead(MIC_PINS[i]);
    if (raw < wMin[i]) wMin[i] = raw;
    if (raw > wMax[i]) wMax[i] = raw;
    float x = raw - dcEst[i];
    float t = (tu - t0us) * 1e-6f;
    float ph = fmodf(w * t, 2.0f * PI);     // mniejszy argument = dokladniejszy sin/cos
    float s = sinf(ph), c = cosf(ph);
    Sss[i] += s * s;  Scc[i] += c * c;  Ssc[i] += s * c;
    Ss[i] += s;       Sc[i] += c;
    Sxs[i] += x * s;  Sxc[i] += x * c;  Sx[i] += x;  Sxx[i] += x * x;
  }
  cnt++;
  if (millis() - winStart >= WIN_MS) closeWin();
}

// uklad 3x3: [Sss Ssc Ss; Ssc Scc Sc; Ss Sc N] * [a b d] = [Sxs Sxc Sx]
bool solve3(float m[3][3], float r[3], float out[3]) {
  float det = m[0][0]*(m[1][1]*m[2][2]-m[1][2]*m[2][1]) - m[0][1]*(m[1][0]*m[2][2]-m[1][2]*m[2][0]) + m[0][2]*(m[1][0]*m[2][1]-m[1][1]*m[2][0]);
  if (fabsf(det) < 1e-9f) return false;
  for (int k = 0; k < 3; k++) {
    float a[3][3];
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) a[i][j] = (j == k) ? r[i] : m[i][j];
    float dk = a[0][0]*(a[1][1]*a[2][2]-a[1][2]*a[2][1]) - a[0][1]*(a[1][0]*a[2][2]-a[1][2]*a[2][0]) + a[0][2]*(a[1][0]*a[2][1]-a[1][1]*a[2][0]);
    out[k] = dk / det;
  }
  return true;
}

void saveAll() {
  if (!fsOk) return;
  if (logCount == 0) { if (LittleFS.exists(LOG_FILE)) LittleFS.remove(LOG_FILE); return; }
  File f = LittleFS.open(LOG_FILE, FILE_WRITE);
  if (!f) return;
  f.write((const uint8_t*)logBuf, sizeof(Meas) * logCount);
  f.close();
}

void loadSaved() {
  if (!fsOk || !LittleFS.exists(LOG_FILE)) return;
  File f = LittleFS.open(LOG_FILE, FILE_READ);
  if (!f) return;
  logCount = 0;
  while (logCount < LOG_MAX && f.read((uint8_t*)&logBuf[logCount], sizeof(Meas)) == sizeof(Meas)) logCount++;
  f.close();
  if (logCount > 0) nextN = logBuf[logCount - 1].n + 1;
  logVersion++;
}

String measCsv(const Meas& m) {
  String s = String((int)m.n) + "," + (m.setup ? "pods" : "bare") + "," + String((int)m.freq) + "," + String((int)m.angle);
  for (int i = 0; i < NUM_MICS; i++) s += "," + String(m.amp[i], 1);
  for (int i = 0; i < NUM_MICS; i++) s += "," + String(m.ph[i], 1);
  for (int i = 0; i < NUM_MICS; i++) s += "," + String(m.rms[i], 1);
  s += "," + String((int)m.fs);
  for (int i = 0; i < NUM_MICS; i++) s += "," + String(m.pk[i], 0);
  return s;
}
const char* CSV_HEADER = "n,setup,freq_hz,angle_deg,ampL,ampR,ampF,ampB,phL,phR,phF,phB,rmsL,rmsR,rmsF,rmsB,fs_per_mic,pkL,pkR,pkF,pkB";

void finishMeasure() {
  measuring = false;
  closeWin();
  float dt = (micros() - t0us) * 1e-6f;
  Meas m;
  m.n = nextN++;  m.angle = curAngle;  m.setup = curSetup;  m.freq = curFreq;
  m.fs = cnt / dt;
  for (int i = 0; i < NUM_MICS; i++) {
    float M[3][3] = {{Sss[i], Ssc[i], Ss[i]}, {Ssc[i], Scc[i], Sc[i]}, {Ss[i], Sc[i], (float)cnt}};
    float R[3] = {Sxs[i], Sxc[i], Sx[i]}, o[3] = {0, 0, 0};
    if (curFreq < 1 || !solve3(M, R, o)) { o[0] = o[1] = 0; }
    m.amp[i] = sqrtf(o[0]*o[0] + o[1]*o[1]) * MIC_GAIN[i];
    m.ph[i]  = atan2f(o[1], o[0]) * 180.0f / PI;
    float mean = Sx[i] / cnt;
    float var = Sxx[i] / cnt - mean * mean;
    m.rms[i] = sqrtf(var > 0 ? var : 0) * MIC_GAIN[i];
    m.pk[i]  = bestPk[i];
  }
  if (logCount == LOG_MAX) { memmove(logBuf, logBuf + 1, sizeof(Meas) * (LOG_MAX - 1)); logCount--; }
  logBuf[logCount++] = m;
  logVersion++;
  saveAll();
  Serial.print("MEAS,"); Serial.println(measCsv(m));
}

// ===== STRONA =====
const char PAGE[] PROGMEM = R"rawliteral(<!DOCTYPE html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>POLAR TEST</title>
<style>
*{box-sizing:border-box}body{margin:0;padding:12px;background:#101114;color:#eceff4;font:15px/1.4 -apple-system,system-ui,Arial,sans-serif}
h1{font-size:19px;margin:0}h2{font-size:15px;margin:0 0 6px}.mut{color:#9aa3b2;font-size:13px}
.card{background:#1b1d22;border-radius:12px;padding:12px;margin:10px 0}
.seg{display:flex;flex-wrap:wrap;gap:6px;margin:8px 0}.seg button{flex:1 0 22%;padding:10px 4px;border:1px solid #2a2d34;border-radius:9px;background:#23262d;color:#eceff4;font-size:15px}
.seg button.on{background:#eceff4;color:#111;font-weight:600}.seg button.done{border-color:#22c55e}
#go{width:100%;padding:16px;font-size:20px;font-weight:700;border:0;border-radius:12px;background:#22c55e;color:#111}
#go:disabled{background:#555;color:#ccc}
table{width:100%;border-collapse:collapse;font-size:13px}th,td{padding:4px 3px;border-bottom:1px solid #2a2d34;text-align:right}th:first-child,td:first-child{text-align:left}
.act{display:flex;gap:6px;margin-top:8px}.act button{flex:1;padding:10px;border:0;border-radius:9px;background:#2b2f37;color:#eceff4}
textarea{width:100%;height:110px;margin-top:8px;background:#0b0c0e;color:#cfd6e4;border:1px solid #2a2d34;border-radius:8px;font:16px ui-monospace,Menlo,monospace}
svg{width:100%;max-width:420px;display:block;margin:0 auto}
</style></head><body>
<h1>POLAR TEST</h1><div class="mut" id="info">connecting...</div>
<div class="card">
 <div class="seg" id="setupSeg"><button data-v="0">Bare mics</button><button data-v="1">With pods</button></div>
 <div class="seg" id="freqSeg"><button data-v="440">440 Hz</button><button data-v="770">770 Hz</button><button data-v="1000">1 kHz</button><button data-v="3000">3 kHz</button><button data-v="0">CLAP</button></div>
 <div class="mut">Speaker angle (0 = in front of FRONT, 90 = RIGHT, 180 = BACK, 270 = LEFT). Green frame = already measured.</div>
 <div class="seg" id="angSeg"></div>
 <button id="go">Measure 3 s</button>
 <div class="mut" id="st"></div>
</div>
<div class="card"><h2 id="ptitle">Polar plot</h2><svg id="plot" viewBox="-150 -150 300 300"></svg>
<div class="mut">yellow LEFT · blue RIGHT · green FRONT · red BACK</div></div>
<div class="card"><h2>Measurements (this setup + frequency)</h2><table id="tab"></table>
<div class="act"><button id="undo">Undo last</button><button id="clear">Clear all</button></div></div>
<div class="card"><h2>Data</h2><div class="act"><button id="copy">Copy CSV</button></div><div class="mut" id="cm"></div><textarea id="csv"></textarea></div>
<script>
const N=['LEFT','RIGHT','FRONT','BACK'],COL=['#facc15','#3b82f6','#22c55e','#ef4444'],$=id=>document.getElementById(id);
let D=null,ver=-1,M=[];
$('angSeg').innerHTML=[...Array(12).keys()].map(k=>`<button data-v="${k*30}">${k*30}°</button>`).join('');
function seg(id,key){$(id).addEventListener('click',e=>{const b=e.target.closest('button');if(!b)return;fetch('/set?'+key+'='+b.dataset.v).then(poll);});}
seg('setupSeg','setup');seg('freqSeg','freq');seg('angSeg','angle');
function mark(id,v){Array.from($(id).children).forEach(b=>b.classList.toggle('on',+b.dataset.v===v));}
$('go').onclick=()=>fetch('/measure').then(poll);
$('undo').onclick=()=>fetch('/undo').then(poll);
$('clear').onclick=()=>{if(confirm('Clear ALL measurements?'))fetch('/clear').then(poll);};
$('copy').onclick=()=>{const t=$('csv');let ok=false;try{t.focus();t.select();t.setSelectionRange(0,t.value.length);ok=document.execCommand('copy');}catch(e){}t.blur();$('cm').textContent=ok?'Copied.':'Tap the text, Select All, Copy.';};
function parse(t){return t.split('\n').filter(l=>/^\d/.test(l)).map(l=>{const a=l.split(',');return{n:+a[0],setup:a[1],f:+a[2],ang:+a[3],amp:a.slice(4,8).map(Number),ph:a.slice(8,12).map(Number),rms:a.slice(12,16).map(Number),pk:a.slice(17,21).map(Number)};});}
function sel(){if(!D)return[];const su=D.setup?'pods':'bare';const by={};M.filter(m=>m.setup===su&&m.f===Math.round(D.freq)).forEach(m=>by[m.ang]=m);return Object.values(by).sort((a,b)=>a.ang-b.ang);}
function V(m){return D.freq<1?(m.pk||[0,0,0,0]):m.amp;}
function render(){
 if(!D)return;
 $('ptitle').textContent=D.freq<1?'Polar plot (CLAP peak-to-peak, each mic scaled to its own max)':'Polar plot (tone amplitude, each mic scaled to its own max)';
 $('info').textContent=`${D.fs?D.fs+' samples/s per mic · ':''}${D.n} measurements saved${D.saved?'':' (NOT in flash!)'}`;
 mark('setupSeg',D.setup);mark('freqSeg',Math.round(D.freq));mark('angSeg',D.angle);
 $('go').disabled=D.busy;$('go').textContent=D.busy?'Measuring...':'Measure 3 s at '+D.angle+'°';
 const S=sel(),done=S.map(m=>m.ang);Array.from($('angSeg').children).forEach(b=>b.classList.toggle('done',done.includes(+b.dataset.v)));
 let h='<tr><th>angle</th>'+N.map((n,i)=>`<th style="color:${COL[i]}">${n[0]} ${D.freq<1?'p2p':'amp'}</th>`).join('')+'<th>φR-φL</th><th>φF-φB</th></tr>';
 S.forEach(m=>{const d=(a,b)=>{let x=a-b;while(x>180)x-=360;while(x<-180)x+=360;return x.toFixed(0)+'°';};
  h+=`<tr><td>${m.ang}°</td>`+V(m).map(a=>a.toFixed(0)).map(v=>`<td>${v}</td>`).join('')+`<td>${d(m.ph[1],m.ph[0])}</td><td>${d(m.ph[2],m.ph[3])}</td></tr>`;});
 $('tab').innerHTML=h;
 // wykres biegunowy: 0 st. u gory, zgodnie z ruchem wskazowek zegara
 let g='';for(const r of [40,80,120])g+=`<circle r="${r}" fill="none" stroke="#333"/>`;
 for(let k=0;k<12;k++){const a=k*30*Math.PI/180;g+=`<line x1="0" y1="0" x2="${125*Math.sin(a)}" y2="${-125*Math.cos(a)}" stroke="#2a2a2a"/><text x="${140*Math.sin(a)}" y="${-140*Math.cos(a)+4}" fill="#777" font-size="9" text-anchor="middle">${k*30}</text>`;}
 for(let i=0;i<4;i++){const mx=Math.max(1,...S.map(m=>V(m)[i]));const pts=S.map(m=>{const a=m.ang*Math.PI/180,r=120*V(m)[i]/mx;return[r*Math.sin(a),-r*Math.cos(a)];});
  if(pts.length>1)g+=`<polygon points="${pts.map(p=>p.join(',')).join(' ')}" fill="${COL[i]}" fill-opacity="0.08" stroke="${COL[i]}" stroke-width="2"/>`;
  pts.forEach(p=>g+=`<circle cx="${p[0]}" cy="${p[1]}" r="2.5" fill="${COL[i]}"/>`);}
 $('plot').innerHTML=g;
 $('st').textContent=D.busy?'measuring… '+(D.freq<1?'CLAP ONCE now!':'keep the tone playing'):(D.last?`last: #${D.last}`:'');
}
function loadLog(){fetch('/log',{cache:'no-store'}).then(r=>r.text()).then(t=>{$('csv').value=t;M=parse(t);render();});}
function poll(){fetch('/data',{cache:'no-store'}).then(r=>r.json()).then(d=>{D=d;if(d.ver!==ver){ver=d.ver;loadLog();}render();}).catch(()=>{$('info').textContent='no connection: is the phone on ESP32_PolarTest WiFi?';});}
setInterval(poll,400);poll();
</script></body></html>)rawliteral";

void handleData() {
  String j = "{\"angle\":" + String(curAngle) + ",\"setup\":" + String(curSetup) + ",\"freq\":" + String((int)curFreq);
  j += ",\"busy\":" + String(measuring ? 1 : 0) + ",\"n\":" + String(logCount) + ",\"ver\":" + String((unsigned long)logVersion);
  j += ",\"saved\":" + String(fsOk ? 1 : 0);
  j += ",\"fs\":" + String(logCount ? (int)logBuf[logCount - 1].fs : 0);
  j += ",\"last\":" + String(logCount ? (int)logBuf[logCount - 1].n : 0) + "}";
  server.send(200, "application/json", j);
}

void handleLog() {
  String s = "# POLAR TEST · gain L/R/F/B 1.22/0.88/0.98/0.93 · 3 s per point · amp = tone amplitude [ADC units, gained], ph = phase [deg], rms = total RMS, pk = clap peak-to-peak in loudest 50 ms window [gained]\n";
  s += CSV_HEADER; s += "\n";
  for (int k = 0; k < logCount; k++) { s += measCsv(logBuf[k]); s += "\n"; }
  server.send(200, "text/plain", s);
}

void handleSet() {
  if (!measuring) {
    if (server.hasArg("angle")) { int v = server.arg("angle").toInt(); if (v >= 0 && v < 360) curAngle = v; }
    if (server.hasArg("setup")) { int v = server.arg("setup").toInt(); if (v == 0 || v == 1) curSetup = v; }
    if (server.hasArg("freq"))  { int v = server.arg("freq").toInt();  if (v == 0 || (v >= 50 && v <= 8000)) curFreq = v; }
  }
  server.send(200, "text/plain", "ok");
}

void setup() {
  stopMotors();
  Serial.begin(115200);
  analogReadResolution(12);
  fsOk = LittleFS.begin(true);
  loadSaved();
  WiFi.softAP(ssid, password);
  server.on("/", []() { server.send_P(200, "text/html", PAGE); });
  server.on("/data", handleData);
  server.on("/log", handleLog);
  server.on("/set", handleSet);
  server.on("/measure", []() { if (!measuring) startMeasure(); server.send(200, "text/plain", "ok"); });
  server.on("/undo", []() {
    if (logCount > 0 && !measuring) { nextN = logBuf[logCount - 1].n; logCount--; logVersion++; saveAll(); }
    server.send(200, "text/plain", "ok");
  });
  server.on("/clear", []() { if (!measuring) { logCount = 0; nextN = 1; logVersion++; saveAll(); } server.send(200, "text/plain", "ok"); });
  server.begin();
  Serial.println("POLAR TEST ready. WiFi: ESP32_PolarTest / 12345678, page: 192.168.4.1");
  Serial.print("CSV: "); Serial.println(CSV_HEADER);
}

void loop() {
  if (measuring) {
    for (int k = 0; k < 32; k++) sampleRound();         // 3 s glownie probkowanie
    if (millis() - measStart >= MEASURE_MS) finishMeasure();
  }
  server.handleClient();
}
