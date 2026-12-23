// ============================================================
//  RAW_DUMP – surowy sygnal 4 mikrofonow do rysunku w pracy
//  Pokazuje: pelna fale zamiast 0/1 z komparatora, poziom DC (~1950),
//  zapas do 0 i 4095 oraz to, ze mikrofony sa czytane po kolei (L, R, F, B),
//  kazdy w innej chwili (czas kazdej probki z micros()).
//  Odczyt tak samo jak w aucie: analogRead po kolei, ADC1, wlaczone Wi-Fi.
//  Strona: WiFi ESP32_RawDump, haslo 12345678, adres 192.168.4.1
//  Trzy nagrania po 600 rund (ok. 150 ms): cisza, ton 440 Hz, klask.
//  Klask: przycisk uzbraja nagrywanie, zapis zaczyna sie sam przy klasnieciu
//  (150 rund sprzed klasku zostaje w nagraniu).
//  Silniki wylaczone na sztywno (piny LOW).
// ============================================================
#include <WiFi.h>
#include <WebServer.h>

const int NUM_MICS = 4;
const int MIC_PINS[NUM_MICS] = {1, 2, 4, 10};          // L, R, F, B jak w aucie
const int MOTOR_PINS[6] = {20, 14, 13, 21, 12, 9};      // L298N: ENA, IN1, IN2, ENB, IN3, IN4

const char* ssid = "ESP32_RawDump";
const char* password = "12345678";
WebServer server(80);

const int N = 600;              // rund na nagranie (ok. 150 ms)
const int PRE = 150;            // klask: tyle rund sprzed wyzwolenia zostaje w nagraniu
const int TRIG = 600;           // klask: odchylenie od DC [ADC], ktore uruchamia zapis
const unsigned long ARM_TIMEOUT_MS = 20000;   // klask: po tylu ms bez klasku rezygnuje
const char* LABELS[3] = {"silence", "tone440", "clap"};

uint32_t tBuf[3][N][NUM_MICS];  // czas probki [us], micros()
uint16_t vBuf[3][N][NUM_MICS];  // wartosc ADC 0-4095
int startIdx[3] = {0, 0, 0};    // indeks pierwszej rundy (klask jest w buforze kolowym)
bool have[3] = {false, false, false};
float fsLast[3] = {0, 0, 0};    // probek na sekunde na mikrofon
uint32_t dataVer = 0;

// stan uzbrojenia klasku
bool armed = false, trig = false;
int ringIdx = 0, left = 0, filled = 0;
float dcClap[NUM_MICS];
unsigned long armStart = 0;
String msg = "ready";

void stopMotors() {
  for (int k = 0; k < 6; k++) { pinMode(MOTOR_PINS[k], OUTPUT); digitalWrite(MOTOR_PINS[k], LOW); }
}

// jedna runda: 4 mikrofony po kolei, czas zapisany tuz przed kazdym odczytem
inline void roundInto(int c, int idx) {
  for (int i = 0; i < NUM_MICS; i++) {
    tBuf[c][idx][i] = micros();
    vBuf[c][idx][i] = analogRead(MIC_PINS[i]);
  }
}

void finish(int c) {
  int first = startIdx[c], last = (startIdx[c] + N - 1) % N;
  float dt = (tBuf[c][last][NUM_MICS - 1] - tBuf[c][first][0]) * 1e-6f;
  fsLast[c] = dt > 0 ? (N - 1) / dt : 0;
  have[c] = true;
  dataVer++;
}

// cisza i ton: nagranie od razu, bez przerw na obsluge strony
void captureNow(int c) {
  for (int k = 0; k < N; k++) roundInto(c, k);
  startIdx[c] = 0;
  finish(c);
  msg = String(LABELS[c]) + " recorded";
}

void armClap() {
  long sum[NUM_MICS] = {0, 0, 0, 0};
  int k = 0;
  unsigned long s = millis();
  while (millis() - s < 100) {                     // DC z 100 ms ciszy
    for (int i = 0; i < NUM_MICS; i++) sum[i] += analogRead(MIC_PINS[i]);
    k++;
  }
  for (int i = 0; i < NUM_MICS; i++) dcClap[i] = (float)sum[i] / k;
  armed = true; trig = false; ringIdx = 0; filled = 0; left = 0;
  armStart = millis();
  msg = "armed: clap once";
}

// wolane w petli, kiedy klask jest uzbrojony
void clapStep() {
  roundInto(2, ringIdx);
  if (filled < N) filled++;
  if (!trig && filled > PRE) {
    for (int i = 0; i < NUM_MICS; i++) {
      if (fabsf(vBuf[2][ringIdx][i] - dcClap[i]) > TRIG) { trig = true; left = N - PRE; break; }
    }
  }
  ringIdx = (ringIdx + 1) % N;
  if (trig && --left <= 0) {
    armed = false;
    startIdx[2] = ringIdx;                          // najstarsza runda w buforze
    finish(2);
    msg = "clap recorded";
  }
}

const char PAGE[] PROGMEM = R"rawliteral(<!DOCTYPE html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>RAW DUMP</title>
<style>
*{box-sizing:border-box}body{margin:0;padding:12px;background:#101114;color:#eceff4;font:15px/1.4 -apple-system,system-ui,Arial,sans-serif}
h1{font-size:19px;margin:0}h2{font-size:15px;margin:0 0 6px}.mut{color:#9aa3b2;font-size:13px}
.card{background:#1b1d22;border-radius:12px;padding:12px;margin:10px 0}
.row{display:flex;gap:6px;flex-wrap:wrap}.row button{flex:1 0 30%;padding:14px 6px;border:0;border-radius:10px;background:#2b2f37;color:#eceff4;font-size:15px}
.row button.done{box-shadow:inset 0 0 0 2px #22c55e}.row button.on{background:#eceff4;color:#111;font-weight:600}
canvas{width:100%;height:300px;background:#0b0c0e;border-radius:8px}
textarea{width:100%;height:110px;margin-top:8px;background:#0b0c0e;color:#cfd6e4;border:1px solid #2a2d34;border-radius:8px;font:16px ui-monospace,Menlo,monospace}
a{color:#93c5fd}
</style></head><body>
<h1>RAW DUMP</h1><div class="mut" id="st">connecting...</div>
<div class="card"><h2>1. Record</h2>
<div class="mut">Silence: do nothing. Tone: phone with ton_440Hz at 0.5 m in front of FRONT. Clap: press, then clap once from 1 m in front of FRONT.</div>
<div class="row" style="margin-top:8px"><button id="c0">Silence</button><button id="c1">Tone 440 Hz</button><button id="c2">Clap (arm)</button></div></div>
<div class="card"><h2>2. Check the plot</h2>
<div class="row"><button data-v="0" class="sel">Silence</button><button data-v="1" class="sel">Tone</button><button data-v="2" class="sel">Clap</button></div>
<div class="row" style="margin:6px 0"><button id="zoom">Show: 20 ms</button></div>
<canvas id="cv" width="1400" height="600"></canvas>
<div class="mut">yellow LEFT · blue RIGHT · green FRONT · red BACK · dashed: 0 and 4095</div></div>
<div class="card"><h2>3. Data</h2><div class="row"><button id="copy">Copy CSV</button></div>
<div class="mut" id="cm"><a href="/csv?dl=1">Download raw_dump.csv</a></div><textarea id="csv"></textarea></div>
<script>
const $=id=>document.getElementById(id),COL=['#facc15','#3b82f6','#22c55e','#ef4444'];
let D=null,ver=-1,R=[[],[],[]],sel=0,zoom=true;
['c0','c1','c2'].forEach((id,c)=>$(id).onclick=()=>fetch('/cap?c='+c).then(poll));
document.querySelectorAll('.sel').forEach(b=>b.onclick=()=>{sel=+b.dataset.v;draw();});
$('zoom').onclick=()=>{zoom=!zoom;$('zoom').textContent=zoom?'Show: 20 ms':'Show: whole recording';draw();};
$('copy').onclick=()=>{const t=$('csv');let ok=false;try{t.focus();t.select();t.setSelectionRange(0,t.value.length);ok=document.execCommand('copy');}catch(e){}t.blur();$('cm').innerHTML=(ok?'Copied. ':'Tap the text, Select All, Copy. ')+'<a href="/csv?dl=1">Download raw_dump.csv</a>';};
function parse(t){R=[[],[],[]];const L={silence:0,tone440:1,clap:2};t.split('\n').forEach(l=>{const a=l.split(',');if(!(a[0] in L))return;R[L[a[0]]].push(a.slice(2).map(Number));});}
function draw(){
 const cv=$('cv'),g=cv.getContext('2d'),W=cv.width,H=cv.height;g.clearRect(0,0,W,H);
 document.querySelectorAll('.sel').forEach(b=>b.classList.toggle('on',+b.dataset.v===sel));
 const rows=R[sel];if(!rows.length){g.fillStyle='#9aa3b2';g.font='28px sans-serif';g.fillText('no recording yet',40,60);return;}
 let t0=0,t1=rows[rows.length-1][6];
 if(zoom){t0=sel===2?Math.max(0,rows[150][0]-5000):0;t1=t0+20000;}
 const X=t=>40+(t-t0)/(t1-t0)*(W-60),Y=v=>H-30-v/4095*(H-60);
 g.setLineDash([8,8]);g.strokeStyle='#555';g.lineWidth=2;[0,4095].forEach(v=>{g.beginPath();g.moveTo(40,Y(v));g.lineTo(W-20,Y(v));g.stroke();});g.setLineDash([]);
 for(let i=0;i<4;i++){g.strokeStyle=COL[i];g.fillStyle=COL[i];g.lineWidth=2;g.beginPath();let f=true;
  rows.forEach(r=>{const t=r[2*i],v=r[2*i+1];if(t<t0||t>t1)return;const x=X(t),y=Y(v);if(f){g.moveTo(x,y);f=false;}else g.lineTo(x,y);});g.stroke();
  if(zoom)rows.forEach(r=>{const t=r[2*i];if(t<t0||t>t1)return;g.fillRect(X(t)-3,Y(r[2*i+1])-3,6,6);});}
 g.fillStyle='#9aa3b2';g.font='24px sans-serif';g.fillText(((t1-t0)/1000).toFixed(0)+' ms',W-110,H-6);
}
function loadCsv(){fetch('/csv',{cache:'no-store'}).then(r=>r.text()).then(t=>{$('csv').value=t;parse(t);draw();});}
function poll(){fetch('/data',{cache:'no-store'}).then(r=>r.json()).then(d=>{D=d;
 $('st').textContent=d.msg+(d.fs.some(x=>x)?' · samples/s per mic: '+d.fs.map(x=>x?x.toFixed(0):'–').join(' / '):'');
 ['c0','c1','c2'].forEach((id,c)=>$(id).classList.toggle('done',!!d.have[c]));
 $('c2').textContent=d.armed?'Waiting for a clap...':'Clap (arm)';
 if(d.ver!==ver){ver=d.ver;loadCsv();}}).catch(()=>{$('st').textContent='no connection: is the phone on ESP32_RawDump WiFi?';});}
setInterval(poll,500);poll();draw();
</script></body></html>)rawliteral";

void handleData() {
  String j = "{\"msg\":\"" + msg + "\",\"armed\":" + String(armed ? 1 : 0) + ",\"ver\":" + String((unsigned long)dataVer);
  j += ",\"have\":[" + String(have[0] ? 1 : 0) + "," + String(have[1] ? 1 : 0) + "," + String(have[2] ? 1 : 0) + "]";
  j += ",\"fs\":[" + String(fsLast[0], 0) + "," + String(fsLast[1], 0) + "," + String(fsLast[2], 0) + "]}";
  server.send(200, "application/json", j);
}

void handleCsv() {
  if (server.hasArg("dl")) server.sendHeader("Content-Disposition", "attachment; filename=raw_dump.csv");
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "text/plain", "");
  server.sendContent("# RAW_DUMP · L,R,F,B = GPIO 1,2,4,10 · t = micros() from the first sample of the recording [us] · adc 0-4095\n");
  server.sendContent("label,round,tL,L,tR,R,tF,F,tB,B\n");
  String chunk;
  chunk.reserve(4200);
  for (int c = 0; c < 3; c++) {
    if (!have[c]) continue;
    uint32_t t0 = tBuf[c][startIdx[c]][0];
    for (int k = 0; k < N; k++) {
      int idx = (startIdx[c] + k) % N;
      chunk += LABELS[c]; chunk += ","; chunk += String(k);
      for (int i = 0; i < NUM_MICS; i++) {
        chunk += ","; chunk += String((unsigned long)(tBuf[c][idx][i] - t0));
        chunk += ","; chunk += String((int)vBuf[c][idx][i]);
      }
      chunk += "\n";
      if (chunk.length() > 4000) { server.sendContent(chunk); chunk = ""; }
    }
  }
  if (chunk.length()) server.sendContent(chunk);
  server.sendContent("");
}

void handleCap() {
  int c = server.hasArg("c") ? server.arg("c").toInt() : -1;
  if (armed) armed = false;                         // nowe polecenie przerywa czekanie na klask
  server.send(200, "text/plain", "ok");
  if (c == 0 || c == 1) captureNow(c);
  else if (c == 2) armClap();
}

void setup() {
  stopMotors();
  Serial.begin(115200);
  analogReadResolution(12);
  WiFi.softAP(ssid, password);
  server.on("/", []() { server.send_P(200, "text/html", PAGE); });
  server.on("/data", handleData);
  server.on("/csv", handleCsv);
  server.on("/cap", handleCap);
  server.begin();
  Serial.println("RAW DUMP ready. WiFi: ESP32_RawDump / 12345678, page: 192.168.4.1");
}

void loop() {
  if (armed) {
    for (int k = 0; k < 16 && armed && !trig; k++) clapStep();     // czekanie: co 16 rund obsluga strony
    if (armed && trig) { while (armed) clapStep(); }                 // po klasku: bez przerw do konca nagrania
    else if (armed && millis() - armStart > ARM_TIMEOUT_MS) { armed = false; msg = "no clap in 20 s, arm again"; }
  }
  server.handleClient();
}
