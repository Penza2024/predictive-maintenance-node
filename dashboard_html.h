#pragma once

const char DASHBOARD_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Predictive Maintenance Node</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
body{font-family:'Segoe UI',system-ui,sans-serif;background:#0d1117;color:#e2e8f0;min-height:100vh}
header{background:#161b22;border-bottom:1px solid #21262d;padding:14px 20px;display:flex;align-items:center;gap:10px}
header h1{font-size:1.1rem;font-weight:600}
header p{font-size:0.72rem;color:#6e7681;margin-top:2px}
.badge{padding:3px 10px;border-radius:20px;font-size:0.7rem;font-weight:700;letter-spacing:.6px}
.ok{background:#0d2818;color:#3fb950}
.monitor{background:#0c2a4a;color:#58a6ff}
.warning{background:#3d2700;color:#d29922}
.critical{background:#3d0914;color:#f85149}
/* live dot pulses on every data refresh */
.live{width:7px;height:7px;border-radius:50%;background:#3fb950;margin-left:auto;transition:background .3s}
.live.flash{background:#fff}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(180px,1fr));gap:14px;padding:16px}
.card{background:#161b22;border:1px solid #21262d;border-radius:10px;padding:18px;transition:border-color .4s ease}
.card.sensor-err{border-color:#f85149!important}
.err-banner{font-size:0.68rem;color:#f85149;background:#3d091422;border-radius:4px;padding:3px 7px;margin-top:6px;display:none}
.card.sensor-err .err-banner{display:block}
.lbl{font-size:0.68rem;color:#8b949e;text-transform:uppercase;letter-spacing:.7px;margin-bottom:6px}
/* CSS transition: values slide smoothly instead of snapping */
.val{font-size:1.9rem;font-weight:700;color:#f0f6fc;line-height:1;transition:color .4s ease}
.unit{font-size:0.82rem;color:#6e7681;margin-left:3px}
.sub{font-size:0.72rem;margin-top:5px;transition:color .4s ease}
.sub.ok{color:#3fb950}.sub.monitor{color:#58a6ff}.sub.warning{color:#d29922}.sub.critical{color:#f85149}
.bar-wrap{height:5px;background:#21262d;border-radius:3px;margin-top:8px;overflow:hidden}
.bar{height:100%;border-radius:3px;transition:width .8s ease,background .4s ease}
.health-wrap{grid-column:1/-1;display:flex;flex-direction:column;align-items:center;gap:8px;padding:8px 0}
/* smooth SVG gauge via CSS transition on stroke-dashoffset */
#gArc{transition:stroke-dashoffset .9s cubic-bezier(.4,0,.2,1)}
.section{font-size:0.68rem;color:#8b949e;text-transform:uppercase;letter-spacing:.7px;padding:4px 16px 6px}
.chart-grid{display:grid;grid-template-columns:1fr 1fr;gap:12px;padding:0 16px 16px}
canvas{width:100%!important;border-radius:6px;display:block}
.thresh{padding:0 16px 20px}
.thresh h3{font-size:0.68rem;color:#8b949e;text-transform:uppercase;letter-spacing:.7px;margin-bottom:10px}
.thresh form{display:grid;grid-template-columns:repeat(auto-fill,minmax(180px,1fr));gap:8px}
.f{display:flex;flex-direction:column;gap:3px}
.f label{font-size:0.68rem;color:#8b949e}
.f input[type=number],.f input[type=text]{background:#0d1117;border:1px solid #21262d;border-radius:5px;color:#e2e8f0;padding:5px 9px;font-size:0.8rem}
.f input:focus{outline:none;border-color:#388bfd}
.f.full{grid-column:1/-1}
.toggle{display:flex;align-items:center;gap:8px;padding:6px 0}
.toggle input[type=checkbox]{width:16px;height:16px;accent-color:#58a6ff;cursor:pointer}
.toggle label{font-size:0.75rem;color:#8b949e;cursor:pointer}
.btn-row{grid-column:1/-1;display:flex;gap:8px;margin-top:4px;flex-wrap:wrap}
.btn{border:none;border-radius:5px;padding:7px 16px;cursor:pointer;font-size:0.8rem}
.btn-green{background:#238636;color:#fff}.btn-green:hover{background:#2ea043}
.btn-red{background:#3d0914;color:#f85149;border:1px solid #f8514944}.btn-red:hover{background:#6a1020}
.footer{font-size:0.67rem;color:#484f58;padding:0 16px 16px}
.msg{font-size:0.82rem;color:#8b949e;text-align:center;min-height:20px}
@media(max-width:520px){.chart-grid{grid-template-columns:1fr}}
</style>
</head>
<body>
<header>
  <div>
    <h1>Predictive Maintenance Node</h1>
    <p>ESP32 &bull; SW-420 &bull; DHT11 &bull; KY-038</p>
  </div>
  <span id="sBadge" class="badge ok" style="margin-right:8px">LOADING</span>
  <div class="live" id="liveDot" title="Live data"></div>
</header>

<div class="grid">
  <div class="card health-wrap">
    <div class="lbl">System Health Index</div>
    <svg width="200" height="118" viewBox="0 0 200 118">
      <defs>
        <linearGradient id="gg" x1="0%" y1="0%" x2="100%" y2="0%">
          <stop offset="0%"   stop-color="#3fb950"/>
          <stop offset="45%"  stop-color="#d29922"/>
          <stop offset="80%"  stop-color="#f85149"/>
          <stop offset="100%" stop-color="#8b1a1a"/>
        </linearGradient>
      </defs>
      <path d="M20,100 A80,80 0 0,1 180,100" fill="none" stroke="#21262d" stroke-width="16" stroke-linecap="round"/>
      <path id="gArc" d="M20,100 A80,80 0 0,1 180,100" fill="none" stroke="url(#gg)" stroke-width="16"
            stroke-linecap="round" stroke-dasharray="251.2" stroke-dashoffset="251.2"/>
      <text id="gVal" x="100" y="93"  text-anchor="middle" font-size="30" font-weight="700" fill="#f0f6fc">--</text>
      <text         x="100" y="113" text-anchor="middle" font-size="10" fill="#6e7681">HEALTH SCORE</text>
      <text x="21"  y="116" font-size="8" fill="#3fb950" text-anchor="middle">0</text>
      <text x="179" y="116" font-size="8" fill="#f85149" text-anchor="middle">100</text>
    </svg>
    <div id="mMsg" class="msg"></div>
  </div>

  <div class="card" id="cardTemp">
    <div class="lbl">Temperature</div>
    <div class="val" id="vTemp">--<span class="unit">°C</span></div>
    <div class="sub" id="sTemp">Reading…</div>
    <div class="bar-wrap"><div class="bar" id="bTemp" style="width:0%"></div></div>
    <div class="err-banner" id="eDHT">&#9888; Sensor error — check GPIO4 wiring &amp; 10k pull-up</div>
  </div>
  <div class="card" id="cardHumid">
    <div class="lbl">Humidity</div>
    <div class="val" id="vHumid">--<span class="unit">%RH</span></div>
    <div class="sub" id="sHumid">Reading…</div>
    <div class="bar-wrap"><div class="bar" id="bHumid" style="width:0%"></div></div>
    <div class="err-banner">&#9888; Sensor error — same DHT11 as temperature</div>
  </div>
  <div class="card" id="cardSound">
    <div class="lbl">Noise Level</div>
    <div class="val" id="vSound">--<span class="unit">%</span></div>
    <div class="sub" id="sSound">0 = silent · 100 = max</div>
    <div class="bar-wrap"><div class="bar" id="bSound" style="width:0%"></div></div>
    <div class="err-banner" id="eSound">&#9888; Sensor error — check GPIO34 wiring</div>
  </div>
  <div class="card" id="cardVib">
    <div class="lbl">Vibration Rate</div>
    <div class="val" id="vVib">--<span class="unit">ev/m</span></div>
    <div class="sub" id="sVib">Events per minute</div>
    <div class="bar-wrap"><div class="bar" id="bVib" style="width:0%"></div></div>
    <div class="err-banner" id="eVib">&#9888; Sensor error — output stuck HIGH, check GPIO14</div>
  </div>
</div>

<div class="section">Trend — last 60 readings</div>
<div class="chart-grid">
  <canvas id="cT" height="110"></canvas>
  <canvas id="cH" height="110"></canvas>
  <canvas id="cS" height="110"></canvas>
  <canvas id="cV" height="110"></canvas>
</div>

<div class="thresh">
  <h3>Threshold &amp; Calibration Configuration</h3>
  <form id="tForm">
    <div class="f"><label>Temp Warn (°C)</label>            <input name="tempWarn"    type="number" step="0.1"></div>
    <div class="f"><label>Temp Critical (°C)</label>        <input name="tempCrit"    type="number" step="0.1"></div>
    <div class="f"><label>Humidity Warn (%)</label>         <input name="humidWarn"   type="number" step="0.1"></div>
    <div class="f"><label>Humidity Critical (%)</label>     <input name="humidCrit"   type="number" step="0.1"></div>
    <div class="f"><label>Vibration Warn (ev/min)</label>   <input name="vibWarn"     type="number"></div>
    <div class="f"><label>Vibration Critical</label>        <input name="vibCrit"     type="number"></div>
    <div class="f"><label>Noise Warn (0–100%)</label>       <input name="soundWarn"   type="number" min="0" max="100"></div>
    <div class="f"><label>Noise Critical (0–100%)</label>   <input name="soundCrit"   type="number" min="0" max="100"></div>
    <div class="f"><label>Temp Offset (°C correction)</label><input name="tempOffset"  type="number" step="0.1"></div>
    <div class="f"><label>Humidity Offset (% correction)</label><input name="humidOffset" type="number" step="0.1"></div>
    <div class="f full">
      <div class="toggle">
        <input type="checkbox" name="soundInverted" id="chkInv">
        <label for="chkInv">KY-038 inverted (LOW voltage = loud) — default ON for LM393 modules</label>
      </div>
    </div>
    <div class="btn-row">
      <button type="submit"  class="btn btn-green">Apply &amp; Save</button>
      <button type="button"  class="btn btn-red"   id="resetBtn">Reset History</button>
    </div>
  </form>
</div>
<div class="footer" id="footer">Last update: —</div>

<script>
const S_LABELS  = ['HEALTHY','MONITOR','WARNING','CRITICAL'];
const S_CLASSES = ['ok','monitor','warning','critical'];
const S_MSGS    = [
  'All systems nominal. No maintenance required.',
  'Minor anomalies detected. Schedule inspection within 30 days.',
  'Elevated stress detected. Schedule maintenance within 7 days.',
  'Critical condition — immediate maintenance required.'
];
const BAR_COLORS = { ok:'#3fb950', monitor:'#58a6ff', warning:'#d29922', critical:'#f85149' };

function fmtUptime(s) {
  const h = Math.floor(s/3600), m = Math.floor((s%3600)/60), sec = s%60;
  return `${String(h).padStart(2,'0')}:${String(m).padStart(2,'0')}:${String(sec).padStart(2,'0')}`;
}
function cls(v,w,c){ return v>=c?'critical':v>=w?'warning':'ok'; }
function sub(id,kl,txt){ const e=document.getElementById(id); e.className='sub '+kl; e.textContent=txt; }
function bar(id,pct,kl){
  const b=document.getElementById(id);
  b.style.width = Math.min(100,pct)+'%';
  b.style.background = BAR_COLORS[kl] || '#3fb950';
}

// Chart: only redraws if data actually changed (avoids 1-Hz flicker)
const chartData = {};
function drawChart(id, data, label, lo, hi, color) {
  const key = data.join(',');
  if (chartData[id] === key) return;
  chartData[id] = key;

  const c = document.getElementById(id);
  const W = c.offsetWidth || 380, H = 110;
  c.width = W; c.height = H;
  const ctx = c.getContext('2d');
  ctx.fillStyle='#0d1117'; ctx.fillRect(0,0,W,H);
  if (data.length < 2) return;
  const p=6, range=(hi-lo)||1;
  const px=i=>p+(W-2*p)*i/(data.length-1);
  const py=v=>H-p-Math.max(0,Math.min(1,(v-lo)/range))*(H-2*p);
  ctx.strokeStyle='#21262d'; ctx.lineWidth=1;
  for(let i=0;i<4;i++){const yy=p+(H-2*p)*i/3;ctx.beginPath();ctx.moveTo(p,yy);ctx.lineTo(W-p,yy);ctx.stroke();}
  const g=ctx.createLinearGradient(0,p,0,H);
  g.addColorStop(0,color+'55'); g.addColorStop(1,color+'00');
  ctx.beginPath();
  data.forEach((v,i)=>i===0?ctx.moveTo(px(i),py(v)):ctx.lineTo(px(i),py(v)));
  ctx.lineTo(px(data.length-1),H-p); ctx.lineTo(px(0),H-p);
  ctx.closePath(); ctx.fillStyle=g; ctx.fill();
  ctx.beginPath(); ctx.strokeStyle=color; ctx.lineWidth=1.5;
  data.forEach((v,i)=>i===0?ctx.moveTo(px(i),py(v)):ctx.lineTo(px(i),py(v)));
  ctx.stroke();
  ctx.fillStyle='#6e7681'; ctx.font='9px sans-serif'; ctx.fillText(label,p+3,p+10);
  ctx.fillStyle=color; ctx.font='bold 10px sans-serif';
  ctx.fillText(data[data.length-1].toFixed(1),W-p-46,p+10);
}

let cfgLoaded = false;
const dot = document.getElementById('liveDot');

async function refresh() {
  try {
    const d = await fetch('/api/data').then(r=>r.json());

    // Pulse the live dot
    dot.classList.add('flash');
    setTimeout(()=>dot.classList.remove('flash'), 200);

    // Gauge (CSS transition handles smooth animation)
    document.getElementById('gArc').setAttribute('stroke-dashoffset',
      (251.2-(d.health/100)*251.2).toFixed(2));
    document.getElementById('gVal').textContent = d.health.toFixed(0);

    const badge=document.getElementById('sBadge');
    badge.textContent=S_LABELS[d.status]; badge.className='badge '+S_CLASSES[d.status];
    document.getElementById('mMsg').textContent=S_MSGS[d.status];

    const { tempWarn:tw,tempCrit:tc, humidWarn:hw,humidCrit:hc,
            vibWarn:vw,vibCrit:vc, soundWarn:sw,soundCrit:sc } = d.cfg;

    // Temperature — show "--" until DHT11 warm-up completes (~4 s)
    const tc2 = d.dhtReady ? cls(d.temp,tw,tc) : 'ok';
    document.getElementById('vTemp').innerHTML =
      (d.dhtReady ? d.temp.toFixed(1) : '--') + '<span class="unit">°C</span>';
    sub('sTemp', tc2, d.dhtReady ? (tc2==='ok'?'Normal':'Elevated') : 'Warming up…');
    bar('bTemp', d.dhtReady ? ((d.temp-tw)/(tc-tw)*100) : 0, tc2);

    // Humidity
    const hc2 = d.dhtReady ? cls(d.humid,hw,hc) : 'ok';
    document.getElementById('vHumid').innerHTML =
      (d.dhtReady ? d.humid.toFixed(1) : '--') + '<span class="unit">%RH</span>';
    sub('sHumid', hc2, d.dhtReady
      ? (d.humid<hw?'Normal range':d.humid<hc?'Elevated':'High — corrosion risk')
      : 'Warming up…');
    bar('bHumid', d.dhtReady ? d.humid : 0, hc2);

    // Noise level (already 0–100%)
    const sc2=cls(d.sound,sw,sc);
    document.getElementById('vSound').innerHTML=d.sound+'<span class="unit">%</span>';
    sub('sSound',sc2,d.sound<10?'Silent':d.sound<sw?'Low':d.sound<sc?'Elevated':'Loud');
    bar('bSound',d.sound,sc2);

    // Vibration
    const vc2=cls(d.vibRate,vw,vc);
    document.getElementById('vVib').innerHTML=d.vibRate+'<span class="unit">ev/m</span>';
    sub('sVib',vc2,d.vibRate===0?'Stable':d.vibRate<vw?'Low':d.vibRate<vc?'Elevated':'Severe');
    bar('bVib',Math.min(d.vibRate/vc*100,100),vc2);

    // Per-sensor error states — toggle red border + show/hide error banner
    const se = d.sensors || {};
    document.getElementById('cardTemp').classList.toggle('sensor-err',  !!se.dhtError);
    document.getElementById('cardHumid').classList.toggle('sensor-err', !!se.dhtError);
    document.getElementById('cardSound').classList.toggle('sensor-err', !!se.soundError);
    document.getElementById('cardVib').classList.toggle('sensor-err',   !!se.vibError);
    if (se.soundError && se.soundMv !== undefined)
      document.getElementById('eSound').textContent =
        `⚠ Sensor error — GPIO34 reading ${se.soundMv} mV (expected >100 mV when connected)`;

    // Charts — only redraws when data changes
    drawChart('cT',d.history.map(r=>r.t),'Temperature °C',0,  60,  '#f85149');
    drawChart('cH',d.history.map(r=>r.h),'Humidity %RH',  0,  100, '#58a6ff');
    drawChart('cS',d.history.map(r=>r.s),'Noise %',       0,  100, '#bc8cff');
    drawChart('cV',d.history.map(r=>r.v),'Vibration ev/m',0,  40,  '#d29922');

    // Populate form once (avoids clobbering user edits mid-session)
    if (!cfgLoaded) {
      const f=document.getElementById('tForm');
      Object.keys(d.cfg).forEach(k=>{
        if (k==='soundInverted') { if(f[k]) f[k].checked=d.cfg[k]; }
        else { if(f[k]) f[k].value=d.cfg[k]; }
      });
      cfgLoaded=true;
    }

    const heapKb = d.heap ? (d.heap/1024).toFixed(0)+'KB' : '?';
    document.getElementById('footer').textContent=
      'Updated: '+new Date().toLocaleTimeString()+
      ' · Uptime: '+fmtUptime(d.uptime)+
      ' · LAN: '+(d.ip!=='0.0.0.0'?d.ip:'—')+
      ' · Hotspot: '+d.apip+
      ' · RSSI: '+d.rssi+' dBm'+
      ' · Heap: '+heapKb;

    dot.style.background='#3fb950';
  } catch(e) {
    dot.style.background='#f85149';
    document.getElementById('sBadge').textContent='OFFLINE';
    document.getElementById('sBadge').className='badge critical';
  }
}

// Form: parseFloat for numbers, handle checkbox separately
document.getElementById('tForm').addEventListener('submit', async e=>{
  e.preventDefault();
  const payload={};
  for(const el of e.target.elements){
    if(!el.name) continue;
    if(el.type==='checkbox') payload[el.name]=el.checked;
    else if(el.value!=='') payload[el.name]=parseFloat(el.value);
  }
  let res;
  try { res = await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(payload)}); }
  catch(e){ alert('Config save failed: network error'); return; }
  if(res.ok){ cfgLoaded=false; }
  else { const msg=await res.text().catch(()=>'Unknown error'); alert('Config rejected: '+msg); }
});

document.getElementById('resetBtn').addEventListener('click', async ()=>{
  if(!confirm('Clear vibration buffer and reading history?')) return;
  await fetch('/api/reset',{method:'POST'});
  cfgLoaded=false;
});

refresh();
setInterval(refresh, 1000);   // 1-second live updates
</script>
</body>
</html>
)rawliteral";
