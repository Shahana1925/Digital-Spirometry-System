// web.h - live dashboard for the spirometer (uses only built-in ESP32 libraries)
// Keep this file in the same folder as spirometer.ino
// Shows: test-quality grade with reasons, flow, volume, peak flow, volume at 1 s, ratio, blow time, pulses,
//        calibration data, respiration rate (needs ENABLE_MIC 1 + MAX9814 on GPIO34),
//        Wi-Fi signal and uptime.
#pragma once
#include <WiFi.h>
#include <WebServer.h>

// ---- EDIT THESE ----
#define USE_AP 0                        // 0 = join your Wi-Fi, 1 = ESP32 makes its own Wi-Fi
const char* WIFI_SSID = "YOUR_WIFI_NAME";      // must be a 2.4 GHz network
const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";
const char* AP_SSID   = "Spirometer";          // used only if USE_AP = 1
const char* AP_PASS   = "12345678";            // at least 8 characters

// ---- Respiration-rate tuning (only used when ENABLE_MIC is 1) ----
const uint8_t  MIC_SAMPLES       = 48;      // ADC readings per 50 ms burst
const float    MIC_MIN_SWING     = 25.0f;   // smaller sound swing than this = "no breathing heard"
const uint32_t BREATH_MIN_GAP_MS = 1200;    // two breaths can't be closer than this (raise it if the rate reads double)
const uint32_t RR_WINDOW_MS      = 30000;   // rate is averaged over the last 30 s
const uint32_t RR_LOST_MS        = 15000;   // no breath for 15 s = signal lost

WebServer server(80);
bool webOk = false;

float respRate = -1, micLevel = 0;          // -1 = not available yet
uint32_t breathTotal = 0;

#if ENABLE_MIC
float micEnv = 0, micFloor = 0, micPeak = 0;
bool micActive = false, micInit = false;
uint32_t lastMicMs = 0, lastBreathMs = 0;
uint32_t breathT[16];
uint8_t breathN = 0;

void micUpdate() {
  uint32_t now = millis();
  if (now - lastMicMs < 50) return;
  lastMicMs = now;
  if (state == ST_RUN) return;               // blowing noise would confuse the count

  int mn = 4095, mx = 0;
  for (uint8_t i = 0; i < MIC_SAMPLES; i++) {
    int v = analogRead(PIN_MIC);
    if (v < mn) mn = v;
    if (v > mx) mx = v;
  }
  float amp = (float)(mx - mn);
  if (!micInit) { micEnv = micFloor = micPeak = amp; micInit = true; }

  micEnv += 0.15f * (amp - micEnv);                                   // smoothed loudness
  if (micEnv < micFloor) micFloor = micEnv; else micFloor += 0.002f * (micEnv - micFloor);
  if (micEnv > micPeak)  micPeak  = micEnv; else micPeak  += 0.004f * (micEnv - micPeak);

  float swing = micPeak - micFloor;
  if (swing < MIC_MIN_SWING) {
    micLevel = 0; micActive = false;
  } else {
    micLevel = constrain((micEnv - micFloor) / swing * 100.0f, 0.0f, 100.0f);
    float hi = micFloor + 0.60f * swing, lo = micFloor + 0.35f * swing;
    if (!micActive && micEnv > hi && now - lastBreathMs >= BREATH_MIN_GAP_MS) {
      micActive = true;
      lastBreathMs = now;
      breathTotal++;
      if (breathN == 16) { memmove(breathT, breathT + 1, 15 * sizeof(uint32_t)); breathN = 15; }
      breathT[breathN++] = now;
    } else if (micActive && micEnv < lo) {
      micActive = false;
    }
  }

  while (breathN > 0 && now - breathT[0] > RR_WINDOW_MS) {               // forget old breaths
    memmove(breathT, breathT + 1, (breathN - 1) * sizeof(uint32_t));
    breathN--;
  }
  respRate = -1;
  if (breathN >= 3 && now - breathT[breathN - 1] < RR_LOST_MS) {
    float r = (breathN - 1) * 60000.0f / (breathT[breathN - 1] - breathT[0]);
    if (r >= 3 && r <= 60) respRate = r;
  }
}
#endif

const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#050c1d">
<title>Digital Spirometer</title>
<style>
:root{--bg:#050c1d;--panel:rgba(16,36,72,.45);--edge:rgba(110,225,255,.2);--cy:#27e3ff;--tl:#2de6c0;--tx:#e6f6ff;--mu:#8aa9c4;--warn:#ffb347;--bad:#ff6b81}
*{box-sizing:border-box}
body{margin:0;min-height:100vh;color:var(--tx);font-family:"Segoe UI","SF Pro Text",system-ui,sans-serif;-webkit-font-smoothing:antialiased;
background:radial-gradient(900px 520px at 12% -8%,rgba(39,227,255,.15),transparent 70%),radial-gradient(800px 520px at 100% 108%,rgba(45,230,192,.11),transparent 70%),var(--bg);background-attachment:fixed}
.wrap{max-width:1120px;margin:0 auto;padding:22px 18px 40px}
header{display:flex;flex-wrap:wrap;justify-content:space-between;align-items:center;gap:14px;margin-bottom:22px}
h1{margin:0;font-size:1.5rem;font-weight:600;letter-spacing:.02em}
header p{margin:3px 0 0;color:var(--mu);font-size:.85rem}
.chips{display:flex;flex-wrap:wrap;gap:8px}
.chip{display:inline-flex;align-items:center;gap:8px;padding:7px 13px;border-radius:99px;font-size:.8rem;font-weight:600;background:var(--panel);border:1px solid var(--edge);backdrop-filter:blur(12px);-webkit-backdrop-filter:blur(12px)}
.chip i,.status i{width:9px;height:9px;border-radius:50%;background:var(--mu);box-shadow:0 0 0 0 transparent;transition:background .3s,box-shadow .3s}
.on i{background:var(--tl);box-shadow:0 0 10px var(--tl)}
.off i{background:var(--bad);box-shadow:0 0 10px var(--bad)}
.grid{display:grid;grid-template-columns:1fr minmax(300px,420px) 1fr;gap:16px;align-items:start}
.col{display:grid;gap:16px}
.card{background:var(--panel);border:1px solid var(--edge);border-radius:20px;padding:18px 20px;backdrop-filter:blur(16px);-webkit-backdrop-filter:blur(16px);box-shadow:inset 0 1px 0 rgba(255,255,255,.08),0 12px 40px rgba(0,0,0,.35)}
h3{margin:0 0 10px;font-size:.78rem;font-weight:600;color:var(--mu);letter-spacing:.06em;text-transform:uppercase}
.num{font-size:3rem;font-weight:600;line-height:1;font-variant-numeric:tabular-nums;color:#fff;text-shadow:0 0 22px rgba(39,227,255,.6)}
.num.sm{font-size:2.1rem}
.u{margin-top:6px;color:var(--mu);font-size:.85rem}
.u span{margin-left:8px;color:var(--cy)}
.meter{height:6px;border-radius:9px;background:rgba(255,255,255,.08);margin-top:14px;overflow:hidden}
.meter i{display:block;height:100%;width:0;border-radius:9px;background:linear-gradient(90deg,var(--tl),var(--cy));box-shadow:0 0 12px var(--cy);transition:width .25s linear}
.mini{display:grid;grid-template-columns:1fr 1fr;gap:14px 12px}
.mini b{display:block;font-size:1.35rem;font-weight:600;font-variant-numeric:tabular-nums}
.mini span{color:var(--mu);font-size:.74rem;line-height:1.3}
.stage{text-align:center;padding:6px 0}
.lungwrap{position:relative;width:min(340px,84vw);aspect-ratio:300/320;margin:0 auto;--g:0}
.lungwrap.rest{animation:rest var(--rrdur,4s) ease-in-out infinite}
@keyframes rest{50%{transform:scale(1.03)}}
.halo{position:absolute;inset:8% 4%;border-radius:50%;background:radial-gradient(circle,rgba(39,227,255,.5),transparent 68%);opacity:calc(.12 + .7*var(--g));transform:scale(calc(.85 + .3*var(--g)))}
.lungwrap svg{position:relative;width:100%;height:100%;overflow:visible;filter:drop-shadow(0 0 calc(6px + 26px*var(--g)) rgba(39,227,255,calc(.28 + .62*var(--g))))}
#lobes{transform-origin:150px 200px}
.status{display:inline-flex;align-items:center;gap:10px;margin-top:10px;padding:8px 18px;border-radius:99px;border:1px solid var(--edge);background:var(--panel);font-weight:600;letter-spacing:.04em}
.status.idle i,.status.result i{background:var(--cy);box-shadow:0 0 10px var(--cy)}
.status.wait i{background:var(--warn);box-shadow:0 0 10px var(--warn);animation:bl 1s infinite}
.status.run i{background:var(--tl);box-shadow:0 0 12px var(--tl);animation:bl .5s infinite}
@keyframes bl{50%{opacity:.25}}
#hint{margin:14px auto 18px;max-width:32ch;color:var(--mu);line-height:1.5;min-height:3em}
.go{font:inherit;font-weight:700;font-size:1.05rem;letter-spacing:.04em;color:#04152b;border:0;border-radius:99px;padding:15px 40px;cursor:pointer;background:linear-gradient(135deg,var(--cy),var(--tl));box-shadow:0 0 28px rgba(39,227,255,.5);transition:transform .15s,box-shadow .3s,background .3s,opacity .3s}
.go:hover:not(:disabled){transform:translateY(-2px);box-shadow:0 0 38px rgba(39,227,255,.75)}
.go:active:not(:disabled){transform:scale(.97)}
.go:disabled{opacity:.4;cursor:default}
.go.stop{color:#fff;background:linear-gradient(135deg,#ff6b81,#ff9a5c);box-shadow:0 0 28px rgba(255,107,129,.5)}
.go:focus-visible,.lnk:focus-visible{outline:2px solid #fff;outline-offset:3px}
#note{display:none;margin:0 0 16px;padding:13px 16px;border-radius:14px;border:1px solid rgba(255,179,71,.4);background:rgba(255,179,71,.1);color:var(--warn);font-weight:600;font-size:.9rem;line-height:1.4}
#note.bad{border-color:rgba(255,107,129,.45);background:rgba(255,107,129,.1);color:var(--bad)}
.wide{margin-top:16px}
canvas{width:100%;display:block}
#cv{height:210px}#cv2{height:64px;margin-top:10px}
.two{display:grid;grid-template-columns:3fr 2fr;gap:16px;margin-top:16px}
.hh{display:flex;justify-content:space-between;align-items:center}
.lnk{font:inherit;font-size:.8rem;color:var(--cy);background:none;border:0;cursor:pointer;padding:4px}
.hr{display:grid;grid-template-columns:1.2fr 1.5fr auto;gap:10px;align-items:center;padding:12px 0;border-top:1px solid var(--edge)}
.hr b{display:block;font-size:1.15rem;font-variant-numeric:tabular-nums}
.hr small,.hr span{display:block;color:var(--mu);font-size:.78rem;line-height:1.5}
.hr em{font-style:normal;font-size:.75rem;font-weight:700;padding:4px 10px;border-radius:99px;color:var(--tl);background:rgba(45,230,192,.12)}
.hr.bad em{color:var(--bad);background:rgba(255,107,129,.12)}
.emp{color:var(--mu);font-size:.9rem;line-height:1.5;margin:6px 0 0}
.kv{display:flex;justify-content:space-between;gap:10px;padding:10px 0;border-top:1px solid var(--edge);font-size:.9rem}
.kv span{color:var(--mu)}
.kv b{font-variant-numeric:tabular-nums}
#rrnote{margin:10px 0 0;font-size:.85rem;line-height:1.45;color:var(--mu)}
#rrnote.warn{color:var(--warn)}
#bc{display:block;margin-top:8px;color:var(--mu);font-size:.78rem}
.qh{display:flex;align-items:center;gap:14px}
.gr{flex:none;width:54px;height:54px;border-radius:16px;display:grid;place-items:center;font-size:1.9rem;font-weight:700;color:#04152b;background:var(--mu)}
.gr.a,.gr.b{background:linear-gradient(135deg,var(--cy),var(--tl))}.gr.c{background:var(--warn)}.gr.d{background:var(--bad)}
#qs{font-size:.88rem;line-height:1.4;color:var(--mu)}
.qm{display:grid;grid-template-columns:1fr 1fr;gap:10px 12px;margin-top:14px}
.qm b{display:block;font-size:1.05rem;font-variant-numeric:tabular-nums}.qm span{color:var(--mu);font-size:.72rem;line-height:1.3}
#ql{list-style:none;margin:12px 0 0;padding:0}
#ql li{padding:9px 0;border-top:1px solid var(--edge);font-size:.82rem;line-height:1.45;color:var(--mu)}
#ql li b{display:block;color:var(--tx);font-size:.86rem}
#ql li.h b{color:var(--bad)}#ql li.s b{color:var(--warn)}
footer{margin-top:28px;text-align:center;color:var(--mu);font-size:.78rem}
@media(max-width:960px){
.grid{grid-template-columns:1fr}.stage{order:-1}.two{grid-template-columns:1fr}
.col{grid-template-columns:1fr 1fr}.col .card:last-child:nth-child(odd){grid-column:1/-1}}
@media(max-width:520px){.col{grid-template-columns:1fr}.num{font-size:2.6rem}.hr{grid-template-columns:1fr 1fr}.hr em{grid-column:1/-1;justify-self:start}}
@media(prefers-reduced-motion:reduce){*{animation:none!important;transition:none!important}}
</style></head><body><div class="wrap">
<header>
<div><h1>Digital Spirometer</h1><p>ESP32 respiratory monitor</p></div>
<div class="chips"><span class="chip" id="md">Connecting</span><span class="chip" id="cal">Calibration</span><span class="chip off" id="conn"><i></i><span id="connt">Offline</span></span></div>
</header>
<div id="note"></div>

<main class="grid">
<section class="col">
<div class="card"><h3>Live flow rate</h3><div class="num" id="fl">0.0</div><div class="u">L/min<span id="fls">0.00 L/s</span></div><div class="meter"><i id="flm"></i></div></div>
<div class="card"><h3>Estimated lung volume</h3><div class="num" id="vo">0.00</div><div class="u">litres exhaled this test</div><div class="meter"><i id="vom"></i></div></div>
<div class="card"><h3>Peak flow (PEF)</h3><div class="num sm" id="pk">-</div><div class="u">L/s</div></div>
</section>

<section class="stage">
<div class="lungwrap" id="lw">
<div class="halo"></div>
<svg viewBox="0 0 300 320" role="img" aria-label="Animated lungs that expand with your measured airflow">
<defs>
<radialGradient id="lg" cx="35%" cy="28%" r="88%"><stop offset="0" stop-color="#a6f9ff"/><stop offset=".32" stop-color="#18b9d8"/><stop offset=".72" stop-color="#0b5a94"/><stop offset="1" stop-color="#07264f"/></radialGradient>
<linearGradient id="rim" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#c4fcff"/><stop offset="1" stop-color="#27e3ff" stop-opacity=".25"/></linearGradient>
<radialGradient id="sp" cx="50%" cy="50%" r="50%"><stop offset="0" stop-color="#fff" stop-opacity=".6"/><stop offset="1" stop-color="#fff" stop-opacity="0"/></radialGradient>
<g id="lobe">
<path d="M138 96C108 92 70 128 52 190C40 232 52 276 92 282C124 286 140 262 140 228Z" fill="url(#lg)" stroke="url(#rim)" stroke-width="2.5"/>
<ellipse cx="88" cy="152" rx="20" ry="40" fill="url(#sp)" transform="rotate(18 88 152)"/>
<g fill="none" stroke="#d8fdff" stroke-opacity=".32" stroke-width="1.7" stroke-linecap="round"><path d="M136 112C118 132 100 162 86 206"/><path d="M118 152C100 152 84 162 70 180"/><path d="M110 186C98 194 90 212 88 236"/><path d="M104 132C92 120 80 122 70 134"/></g>
</g>
</defs>
<g id="lobes"><use href="#lobe"/><use href="#lobe" transform="translate(300 0) scale(-1 1)"/></g>
<rect x="143" y="14" width="14" height="108" rx="7" fill="url(#rim)"/>
<g stroke="#04152b" stroke-opacity=".35" stroke-width="1.5"><path d="M143 34h14M143 54h14M143 74h14M143 94h14"/></g>
<g fill="none" stroke="url(#rim)" stroke-width="6" stroke-linecap="round"><path d="M150 114C150 132 138 142 122 152"/><path d="M150 114C150 132 162 142 178 152"/></g>
</svg>
</div>
<div class="status idle" id="status"><i></i><span id="st">Connecting</span></div>
<p id="hint" aria-live="polite">Looking for the spirometer...</p>
<button class="go" id="go" disabled>Start test</button>
</section>

<section class="col">
<div class="card"><h3>Test details</h3>
<div class="mini">
<div><b id="f1">-</b><span>Volume at 1 s<br>FEV1, litres</span></div>
<div><b id="ra">-</b><span>FEV1 / total<br>percent</span></div>
<div><b id="du">-</b><span>Blow time<br>seconds</span></div>
<div><b id="pu">0</b><span>Sensor pulses<br>counted</span></div>
</div></div>
<div class="card"><h3>Test quality</h3>
<div class="qh"><div class="gr" id="qg">-</div><div id="qs">Finish a test to see a quality grade and the reasons behind it.</div></div>
<div class="qm"><div><b id="qb">-</b><span>Back-extrapolated<br>volume, L</span></div><div><b id="qp">-</b><span>Time to peak<br>flow, ms</span></div><div><b id="qe">-</b><span>Forced blow time<br>seconds</span></div><div><b id="qt">-</b><span>Volume in last second<br>of flow, L</span></div></div>
<ul id="ql"></ul></div>
<div class="card"><h3>Resting breathing</h3>
<div class="num sm" id="rr">-</div><div class="u">breaths per minute</div>
<p id="rrnote">Connecting...</p>
<canvas id="cv2"></canvas><small id="bc"></small></div>
</section>
</main>

<section class="card wide"><h3>Real-time breathing graph (flow, L/min)</h3><canvas id="cv"></canvas></section>

<div class="two">
<section class="card">
<div class="hh"><h3>Test history</h3><button class="lnk" id="clr">Clear history</button></div>
<div id="hist"></div>
<p class="emp" id="none">No tests yet. Press Start test and blow steadily into the tube. Results are saved in this browser.</p>
</section>
<section class="card"><h3>Device and calibration</h3>
<div class="kv"><span>Calibration</span><b id="k1">-</b></div>
<div class="kv"><span>Pulses per litre</span><b id="k2">-</b></div>
<div class="kv"><span>Calibration runs saved</span><b id="k3">-</b></div>
<div class="kv"><span>Known calibration volume</span><b id="k4">-</b></div>
<div class="kv"><span>Microphone</span><b id="k5">-</b></div>
<div class="kv"><span>Wi-Fi signal</span><b id="k6">-</b></div>
<div class="kv"><span>Uptime</span><b id="k7">-</b></div>
</section>
</div>
<footer>Learning prototype. Not a medical device.</footer>
</div>
<script>
const $=id=>document.getElementById(id);
const REF_MIN=10,VOL_MAX=5; /* REF_MIN: smallest L/min used to scale the lungs; VOL_MAX: litres that fill the volume bar */
let pts=[],mic=[],prev=null,cur='idle',ok=false,busy=false,lastB=-1,fref=REF_MIN,target=0,lvl=0,hist=[];
try{hist=JSON.parse(localStorage.getItem('spiroHist')||'[]');}catch(e){}
const lobes=$('lobes'),lw=$('lw'),go=$('go');
const names={idle:'Ready',wait:'Waiting for breath',run:'Measuring',result:'Test complete'};
const hints={
 MEASURE:{idle:'Press Start test, then blow steadily into the tube.',wait:'Take a deep breath and blow into the tube.',run:'Keep going until you run out of air.',result:'Review your result, or press Test again.'},
 CALIBRATE:{idle:'Press Start counting, pass the known volume through, then press Stop.',wait:'Waiting for flow.',run:'Pass the known volume through, then press Stop counting.',result:'Press Next run for another calibration pass.'}
};
/* lungs: quick to expand, slower to relax. Target comes only from live flow sent by the ESP32. */
function frame(){
  lvl+=(target-lvl)*(target>lvl?.18:.07);
  if(Math.abs(target-lvl)<.001)lvl=target;
  lobes.style.transform='scale('+(1+.16*lvl).toFixed(4)+')';
  lw.style.setProperty('--g',lvl.toFixed(3));
  requestAnimationFrame(frame);
}
requestAnimationFrame(frame);

function line(id,a,n,fix,unit){
  const c=$(id),r=c.getBoundingClientRect(),k=window.devicePixelRatio||1;
  const w=Math.round(r.width*k),h=Math.round(r.height*k);
  if(!w||!h)return;
  if(c.width!==w||c.height!==h){c.width=w;c.height=h;}
  const x=c.getContext('2d');x.clearRect(0,0,w,h);
  x.strokeStyle='rgba(110,225,255,.14)';x.lineWidth=k;
  for(let i=0;i<4;i++){const y=h*i/4+k;x.beginPath();x.moveTo(0,y);x.lineTo(w,y);x.stroke();}
  if(a.length<2)return;
  const m=fix||Math.max(10,...a)*1.1;
  const X=i=>i/(n-1)*w,Y=v=>h-4*k-(v/m)*(h-16*k);
  x.beginPath();x.moveTo(X(0),Y(a[0]));
  for(let i=1;i<a.length;i++)x.quadraticCurveTo(X(i-1),Y(a[i-1]),(X(i-1)+X(i))/2,(Y(a[i-1])+Y(a[i]))/2);
  const L=a.length-1;x.lineTo(X(L),Y(a[L]));
  x.strokeStyle='#27e3ff';x.lineWidth=2.5*k;x.lineJoin='round';x.shadowColor='#27e3ff';x.shadowBlur=12*k;x.stroke();x.shadowBlur=0;
  x.lineTo(X(L),h);x.lineTo(X(0),h);x.closePath();
  const g=x.createLinearGradient(0,0,0,h);g.addColorStop(0,'rgba(39,227,255,.35)');g.addColorStop(1,'rgba(39,227,255,0)');
  x.fillStyle=g;x.fill();
  if(unit){x.fillStyle='#8aa9c4';x.font=(11*k)+'px sans-serif';x.fillText(m.toFixed(0)+' '+unit,6*k,13*k);}
}
function draw(){line('cv',pts,150,0,'L/min');line('cv2',mic,240,100,'');}
function note(t,bad){const n=$('note');n.textContent=t;n.className=bad?'bad':'';n.style.display=t?'block':'none';}
function save(){try{localStorage.setItem('spiroHist',JSON.stringify(hist));}catch(e){}}
function renderHist(){
  $('none').style.display=hist.length?'none':'block';
  $('clr').style.display=hist.length?'inline':'none';
  $('hist').innerHTML=hist.map(h=>{const t=new Date(h.ts);
    return '<div class="hr'+(h.bad?' bad':'')+'"><div><b>'+(+h.vol).toFixed(2)+' L</b><small>'+t.toLocaleDateString([],{day:'numeric',month:'short'})+', '+t.toLocaleTimeString([],{hour:'2-digit',minute:'2-digit'})+'</small></div><div><span>Peak flow '+(+h.pk).toFixed(2)+' L/s</span><span>FEV1 '+(+h.f1).toFixed(2)+' L, '+(+h.du).toFixed(1)+' s</span></div><em>'+(h.g?'Grade '+h.g:(h.bad?'Check':'Valid'))+'</em></div>';}).join('');
}
$('clr').onclick=()=>{hist=[];save();renderHist();};
function rrView(d){
  const n=$('rrnote');n.className='';
  if(!d.micOn){$('rr').textContent='-';n.textContent='Microphone is off. Set ENABLE_MIC to 1 in spirometer.ino and wire the MAX9814 to GPIO34.';return;}
  if(d.rr<0){$('rr').textContent='-';n.textContent='Listening. Breathe normally near the microphone. It needs about 3 breaths.';return;}
  $('rr').textContent=Math.round(d.rr);
  const out=d.rr<12||d.rr>20;
  n.textContent=(d.rr<12?'Slower than':d.rr>20?'Faster than':'Within')+' the typical adult resting range of 12 to 20.';
  if(out)n.className='warn';
}
/* quality reasons: [1=fails the test / 0=advice only, title, explanation]. Bits match QF_* in spirometer.ino */
function qReasons(d){
  const r=[],f=d.qf,lim=Math.max(0.1,0.05*d.vol);
  if(f&1)r.push([1,'Slow or hesitant start','Volume exhaled before the true start was '+d.bev.toFixed(2)+' L (limit '+lim.toFixed(2)+' L). Blast out the moment you start.']);
  if(f&2)r.push([1,'Flow dipped, then recovered'+(d.dipt>=0?' at '+d.dipt.toFixed(2)+' s':''),'Looks like a cough, a hesitation or a second effort. If it happened before 1 s, the 1-second volume is not reliable.']);
  if(f&4)r.push([1,'Ended abruptly','Flow was still '+Math.round(d.endf*100)+'% of peak when it stopped. Keep blowing until the flow fades out by itself.']);
  if(f&8)r.push([1,'Blow longer','The blow lasted '+d.fet.toFixed(1)+' s and the last second before the sensor went quiet still carried '+d.tail.toFixed(2)+' L (no plateau).']);
  if(f&16)r.push([0,'Slow rise to peak flow','Peak came '+Math.round(d.tpef*1000)+' ms after the start. A turbine sensor adds some lag, so treat this as advice.']);
  if(f&32)r.push([0,'Above the sensor range','Peak flow was higher than the range set in SENSOR_MAX_LPM, so volume may be under-read.']);
  if(f&128)r.push([0,'Very long blow','Only the first part was analysed (timestamp buffer full).']);
  if(f&64)r.push([0,'Not calibrated','Volumes are approximate until you run calibration.']);
  return r;
}
function qView(d){
  const g=$('qg'),ul=$('ql'),on=d.state==='result'&&d.qok&&!d.nof;
  if(!on){
    g.textContent='-';g.className='gr';ul.innerHTML='';
    $('qs').textContent='Finish a test to see a quality grade and the reasons behind it.';
    ['qb','qp','qe','qt'].forEach(i=>$(i).textContent='-');return;
  }
  const r=qReasons(d);
  g.textContent=d.grade;g.className='gr '+d.grade.toLowerCase();
  $('qs').textContent=r.length?(d.hard?'This test needs a retry. ':'Usable, with advice. ')+r.length+' point'+(r.length>1?'s':'')+' below.':'All checks passed.';
  $('qb').textContent=d.bev.toFixed(2);$('qp').textContent=Math.round(d.tpef*1000);
  $('qe').textContent=d.fet.toFixed(1);$('qt').textContent=d.tail.toFixed(2);
  ul.innerHTML=r.map(x=>'<li class="'+(x[0]?'h':'s')+'"><b>'+x[1]+'</b>'+x[2]+'</li>').join('');
}
function upTime(s){const h=Math.floor(s/3600),m=Math.floor(s%3600/60);return h?h+' h '+m+' min':m+' min '+(s%60)+' s';}
function conn(on){ok=on;$('conn').className='chip '+(on?'on':'off');$('connt').textContent=on?'Connected':'Offline';go.disabled=!on;}
const sleep=ms=>new Promise(r=>setTimeout(r,ms));
go.onclick=async()=>{
  if(!ok||go.disabled)return;go.disabled=true;
  try{await fetch('/press');if(cur==='result'){await sleep(350);await fetch('/press');}}catch(e){}
  setTimeout(()=>{go.disabled=!ok;},500);
};
async function tick(){
  if(busy)return;busy=true;
  try{
    const d=await(await fetch('/data')).json();
    const run=d.state==='run',res=d.state==='result',cal=d.mode!=='MEASURE';
    cur=d.state;conn(true);
    $('status').className='status '+d.state;
    $('st').textContent=names[d.state]||d.state;
    $('md').textContent=cal?'Calibration mode':'Measure mode';
    $('cal').textContent=d.cal?'Calibrated':'Not calibrated';
    $('hint').textContent=(res&&d.nof)?'No breath detected. Check the tube, then press Test again.':((hints[d.mode]||hints.MEASURE)[d.state]||'');
    go.textContent={idle:cal?'Start counting':'Start test',wait:'Cancel test',run:cal?'Stop counting':'Stop test',result:cal?'Next run':'Test again'}[d.state];
    go.className='go'+((run||d.state==='wait')?' stop':'');
    if(d.state==='wait'&&prev!=='wait'){pts=[];fref=REF_MIN;}
    if(run){fref=Math.max(fref,d.flow);pts.push(d.flow);if(pts.length>150)pts.shift();}
    target=run?Math.min(1,d.flow/fref):0;
    $('fl').textContent=run?d.flow.toFixed(1):'0.0';
    $('fls').textContent=(run?d.flow/60:0).toFixed(2)+' L/s';
    $('flm').style.width=(run?Math.min(100,d.flow/fref*100):0)+'%';
    $('vo').textContent=d.vol.toFixed(2);
    $('vom').style.width=Math.min(100,d.vol/VOL_MAX*100)+'%';
    const has=(run||res)&&!d.nof;
    $('pk').textContent=has?d.peak.toFixed(2):'-';
    $('f1').textContent=has?d.fev1.toFixed(2):'-';
    $('ra').textContent=res&&d.vol>0?Math.min(100,d.fev1/d.vol*100).toFixed(0):'-';
    $('du').textContent=has?d.dur.toFixed(1):'-';
    $('pu').textContent=d.pulses;
    if(res&&d.nof)note('No flow detected. Check the tube and the sensor direction.',1);
    else if(res&&d.qok&&d.hard)note('Grade '+d.grade+': '+qReasons(d)[0][1]+'. Try the test again.',1);
    else if(res&&d.cough)note('Possible cough or spike in the flow. Try the test again.',1);
    else if(cal)note('Calibration mode: numbers are pulse counts, not a breath test.');
    else if(!d.cal)note('Not calibrated yet, so the numbers are only approximate.');
    else note('');
    if(prev!==null&&res&&prev!=='result'&&!cal&&d.vol>0&&!d.nof){
      hist.unshift({ts:Date.now(),vol:d.vol,pk:d.peak,f1:d.fev1,du:d.dur,bad:d.qok?!!d.hard:d.cough,g:d.qok?d.grade:''});
      if(hist.length>20)hist.pop();
      save();renderHist();
    }
    rrView(d);qView(d);
    if(d.micOn&&d.rr>0&&!run){lw.classList.add('rest');lw.style.setProperty('--rrdur',(60/d.rr).toFixed(2)+'s');}else lw.classList.remove('rest');
    if(d.micOn){mic.push(d.mic);if(mic.length>240)mic.shift();}
    if(d.breaths!==lastB)lastB=d.breaths;
    $('bc').textContent=d.micOn?d.breaths+(d.breaths===1?' breath':' breaths')+' counted since power on':'Microphone off';
    $('k1').textContent=d.cal?'Calibrated':'Not calibrated';
    $('k2').textContent=d.ppl.toFixed(0);
    $('k3').textContent=d.runs;
    $('k4').textContent=d.calvol.toFixed(2)+' L';
    $('k5').textContent=d.micOn?'On':'Off';
    $('k6').textContent=d.rssi?d.rssi+' dBm':'Own network';
    $('k7').textContent=upTime(d.up);
    prev=d.state;draw();
  }catch(e){
    conn(false);target=0;
    $('st').textContent='Offline';$('status').className='status';
    $('hint').textContent='Lost connection. Check that your phone is on the same Wi-Fi as the spirometer.';
  }
  busy=false;
}
renderHist();
window.addEventListener('resize',draw);
setInterval(tick,250);tick();
</script></body></html>
)rawliteral";

void handleRoot() { server.send_P(200, "text/html", PAGE); }

// Start/Stop button on the web page = same as pressing the physical button
void handlePress() {
  webPress = true;
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/plain", "ok");
}

void handleData() {
  float flow = 0, vol = 0, peak = 0, f1 = 0, dur = 0;
  const char* st = "idle";
  uint32_t p = getPulses();
  switch (state) {
    case ST_IDLE:   st = "idle"; break;
    case ST_WAIT:   st = "wait"; break;
    case ST_RUN:    st = "run";
                    flow = liveLps * 60.0f; vol = p / pulsesPerLiter;
                    peak = peakLps; f1 = fev1;
                    dur = (millis() - blowStartMs) / 1000.0f; break;
    case ST_RESULT: st = "result";
                    vol = volumeL; peak = peakLps; f1 = fev1; dur = durationS; break;
  }
  int rssi = 0;
#if !USE_AP
  rssi = WiFi.RSSI();
#endif
  bool qk = (state == ST_RESULT) && !noFlow && qual.ok;
  char buf[900];
  snprintf(buf, sizeof(buf),
           "{\"mode\":\"%s\",\"state\":\"%s\",\"flow\":%.2f,\"vol\":%.3f,"
           "\"peak\":%.3f,\"fev1\":%.3f,\"cough\":%s,\"cal\":%s,\"ppl\":%.1f,"
           "\"dur\":%.1f,\"pulses\":%lu,\"runs\":%u,\"calvol\":%.2f,\"nof\":%s,"
           "\"micOn\":%s,\"rr\":%.1f,\"mic\":%.0f,\"breaths\":%lu,\"rssi\":%d,\"up\":%lu,"
           "\"qok\":%s,\"grade\":\"%c\",\"qf\":%u,\"hard\":%d,\"bev\":%.3f,\"tpef\":%.3f,\"fet\":%.1f,"
           "\"tail\":%.3f,\"endf\":%.2f,\"dipt\":%.2f}",
           mode == MODE_MEASURE ? "MEASURE" : "CALIBRATE", st, flow, vol, peak, f1,
           cough ? "true" : "false", calibrated ? "true" : "false", pulsesPerLiter,
           dur, (unsigned long)p, (unsigned)calRuns, calVolumeL, noFlow ? "true" : "false",
           ENABLE_MIC ? "true" : "false", respRate, micLevel, (unsigned long)breathTotal,
           rssi, (unsigned long)(millis() / 1000),
           qk ? "true" : "false", qk ? qual.grade : '-', (unsigned)(qk ? qual.flags : 0),
           (qk && (qual.flags & Q_HARD_MASK)) ? 1 : 0,
           qk ? qual.bevL : 0.0f, qk ? qual.tpefS : 0.0f, qk ? qual.fetS : 0.0f,
           qk ? qual.tailL : 0.0f, qk ? qual.endFrac : 0.0f, qk ? qual.dipT : -1.0f);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", buf);
}

void webSetup() {
  IPAddress ip;
#if USE_AP
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  ip = WiFi.softAPIP();
  Serial.printf("Wi-Fi network '%s' created. Join it on your phone.\n", AP_SSID);
#else
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("Connecting to Wi-Fi");
  uint32_t t = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t < 15000) {
    delay(300);
    Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Wi-Fi failed (check name/password, 2.4 GHz only). Running without web page.");
    show("WIFI", "FAILED", "Check name/password", "2.4 GHz only");
    delay(2500);
    return;
  }
  ip = WiFi.localIP();
#endif
  WiFi.setSleep(false);
  server.on("/", handleRoot);
  server.on("/data", handleData);
  server.on("/press", handlePress);
  server.begin();
  webOk = true;
  Serial.print("Open in your browser: http://");
  Serial.println(ip);
  show("WEB PAGE", "", ip.toString().c_str(), "Open in browser");
  delay(3000);
}

void webLoop() {
#if ENABLE_MIC
  micUpdate();
#endif
  if (webOk) server.handleClient();
}
