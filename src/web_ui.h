#pragma once
#include <pgmspace.h>

// Single-page UI served from flash. Self-contained: no external assets.
static const char INDEX_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>MyCasita</title>
<style>
:root{
  color-scheme:dark;
  --page:#0d0d0d; --surface:#1a1a19;
  --ink:#ffffff; --ink-2:#c3c2b7; --muted:#898781;
  --grid:#2c2c2a; --axis:#383835; --ring:rgba(255,255,255,0.10);
  --temp:#d95926; --hum:#3987e5; --tipbg:#0d0d0dee;
  --good:#0ca30c; --warn:#fab219; --crit:#d03b3b;
}
:root[data-theme="light"]{
  color-scheme:light;
  --page:#f9f9f7; --surface:#fcfcfb;
  --ink:#0b0b0b; --ink-2:#52514e; --muted:#898781;
  --grid:#e1e0d9; --axis:#c3c2b7; --ring:rgba(11,11,11,0.10);
  --temp:#eb6834; --hum:#2a78d6; --tipbg:#fcfcfbee;
}
*{box-sizing:border-box;margin:0}
body{background:var(--page);color:var(--ink);
  font:15px/1.5 system-ui,-apple-system,"Segoe UI",sans-serif;
  padding:20px 14px 40px}
.wrap{max-width:680px;margin:0 auto;display:grid;gap:14px}
header{display:flex;align-items:center;justify-content:space-between;padding:2px 4px}
h1{font-size:19px;font-weight:650;letter-spacing:.2px}
header small{color:var(--muted)}
.hright{display:flex;gap:8px;align-items:center}
.chipbtn{background:var(--surface);border:1px solid var(--ring);border-radius:999px;
  color:var(--ink-2);padding:5px 12px;font:inherit;font-size:12.5px;
  font-weight:500;cursor:pointer}
.card{background:var(--surface);border:1px solid var(--ring);border-radius:12px;padding:16px}
.tiles{display:grid;grid-template-columns:1fr 1fr;gap:14px}
.tile .lbl{display:flex;align-items:center;gap:8px;color:var(--ink-2);font-size:13px}
.swatch{width:10px;height:10px;border-radius:3px;flex:none}
.tile .val{font-size:44px;font-weight:600;line-height:1.15;margin-top:6px}
.tile .val small{font-size:20px;color:var(--ink-2);font-weight:500;margin-left:2px}
.tile .sub{color:var(--muted);font-size:12px}
.chips{display:flex;flex-wrap:wrap;gap:8px}
.chip{display:flex;align-items:center;gap:7px;background:var(--surface);
  border:1px solid var(--ring);border-radius:999px;padding:5px 12px;
  font-size:12.5px;color:var(--ink-2)}
.dot{width:8px;height:8px;border-radius:50%;flex:none;background:var(--muted)}
.seg{display:flex;gap:6px;flex-wrap:wrap}
.seg button{background:var(--surface);border:1px solid var(--ring);border-radius:8px;
  color:var(--ink-2);padding:6px 14px;font:inherit;font-size:13px;cursor:pointer}
.seg button.on{color:var(--ink);border-color:var(--hum);font-weight:650}
h2{font-size:13px;font-weight:600;color:var(--ink-2);margin-bottom:2px}
.chart-head{display:flex;justify-content:space-between;align-items:baseline}
.chart-head span{color:var(--muted);font-size:12px}
.cwrap{position:relative;margin-top:8px}
canvas{width:100%;height:150px;display:block;touch-action:pan-y}
.tip{position:absolute;pointer-events:none;background:var(--tipbg);border:1px solid var(--ring);
  border-radius:8px;padding:5px 9px;font-size:12.5px;white-space:nowrap;display:none;
  transform:translate(-50%,-115%);color:var(--ink)}
.tip small{color:var(--muted)}
.empty{position:absolute;inset:0;display:flex;align-items:center;justify-content:center;
  color:var(--muted);font-size:13px}
.overlay{position:fixed;inset:0;background:rgba(0,0,0,.55);display:none;
  align-items:flex-start;justify-content:center;padding:30px 14px;z-index:10;overflow:auto}
.overlay.open{display:flex}
.modal{background:var(--surface);border:1px solid var(--ring);border-radius:14px;
  max-width:460px;width:100%;padding:18px}
.mhead{display:flex;justify-content:space-between;align-items:center}
.mhead h2{font-size:15px;color:var(--ink)}
.x{background:none;border:0;color:var(--muted);font-size:18px;cursor:pointer;padding:2px 8px}
.section{margin-top:16px}
.section h3{font-size:11.5px;color:var(--muted);font-weight:600;
  text-transform:uppercase;letter-spacing:.6px;margin-bottom:8px}
.note{color:var(--muted);font-size:12px;margin-top:6px}
form{display:grid;gap:10px}
.row2{display:grid;grid-template-columns:2fr 1fr;gap:10px}
label{display:grid;gap:4px;font-size:12.5px;color:var(--ink-2)}
input[type=text],input[type=number],input[type=password]{
  background:var(--page);border:1px solid var(--ring);border-radius:8px;
  color:var(--ink);padding:8px 10px;font:inherit;font-size:14px;width:100%}
input:focus{outline:2px solid var(--hum);outline-offset:-1px}
.switch{display:flex;align-items:center;gap:10px;font-size:14px;color:var(--ink)}
.switch input{width:18px;height:18px;accent-color:var(--hum)}
.actions{display:flex;align-items:center;gap:12px;margin-top:2px}
.save{background:var(--hum);border:0;border-radius:8px;color:#fff;
  padding:9px 18px;font:inherit;font-weight:600;cursor:pointer}
.save:active{filter:brightness(.85)}
#saveMsg{font-size:13px;color:var(--muted)}
footer{display:flex;justify-content:space-between;color:var(--muted);font-size:12px;padding:0 4px}
footer a{color:var(--ink-2)}
@media(max-width:460px){.tiles{grid-template-columns:1fr}.row2{grid-template-columns:1fr}}
</style>
</head>
<body>
<div class="wrap">
  <header><h1 id="ttl">MyCasita</h1><div class="hright"><small id="host">…</small>
    <button id="gearBtn" class="chipbtn" type="button" aria-label="settings">⚙ Settings</button>
    <button id="themeBtn" class="chipbtn" type="button" aria-label="toggle day/night mode">☀ Day</button>
  </div></header>

  <div class="tiles">
    <div class="card tile">
      <div class="lbl"><span class="swatch" style="background:var(--temp)"></span>Temperature</div>
      <div class="val"><span id="tv">–</span><small id="tunit">°C</small></div>
      <div class="sub" id="tsub">waiting for reading…</div>
    </div>
    <div class="card tile">
      <div class="lbl"><span class="swatch" style="background:var(--hum)"></span>Humidity</div>
      <div class="val"><span id="hv">–</span><small>%</small></div>
      <div class="sub" id="hsub">waiting for reading…</div>
    </div>
  </div>

  <div class="chips">
    <span class="chip"><span class="dot" id="wifiDot"></span><span id="wifiTxt">WiFi</span></span>
    <span class="chip"><span class="dot" id="mqttDot"></span><span id="mqttTxt">MQTT</span></span>
    <span class="chip"><span class="dot"></span><span id="upTxt">Uptime –</span></span>
  </div>

  <div class="seg" id="ranges">
    <button data-r="3" class="on">3 h</button>
    <button data-r="24">24 h</button>
    <button data-r="72">3 d</button>
    <button data-r="168">1 w</button>
    <button data-r="336">2 w</button>
  </div>

  <div class="card">
    <div class="chart-head"><h2>Temperature</h2><span id="tres">1 point / min</span></div>
    <div class="cwrap"><canvas id="tc"></canvas><div class="tip" id="tct"></div>
      <div class="empty" id="tce">collecting data…</div></div>
  </div>

  <div class="card">
    <div class="chart-head"><h2>Humidity</h2><span id="hres">1 point / min</span></div>
    <div class="cwrap"><canvas id="hc"></canvas><div class="tip" id="hct"></div>
      <div class="empty" id="hce">collecting data…</div></div>
  </div>

  <footer><span id="fw">MyCasita</span><span><a href="/openapi.json">API</a> &nbsp;·&nbsp;
    <a href="#" id="csv">Download CSV</a></span></footer>
</div>

<div class="overlay" id="overlay">
  <div class="modal" role="dialog" aria-label="Settings">
    <div class="mhead"><h2>Settings</h2>
      <button class="x" id="closeBtn" type="button" aria-label="close">✕</button></div>

    <div class="section">
      <h3>Display</h3>
      <div class="seg" id="unitSeg">
        <button data-u="c" class="on">°C</button>
        <button data-u="f">°F</button>
      </div>
      <div class="note">Display only — MQTT always publishes °C.</div>
    </div>

    <form id="cfg" onsubmit="return saveCfg(event)">
      <div class="section">
        <h3>Device</h3>
        <label>Device name<input type="text" id="dname" placeholder="mycasita" maxlength="24"></label>
        <div class="note">Used for the .local address, OTA and the setup hotspot.
          Saving a new name restarts the device.</div>
      </div>
      <div class="section">
        <h3>MQTT publishing</h3>
        <div style="display:grid;gap:10px">
        <label class="switch"><input type="checkbox" id="men">Publish readings to an MQTT broker</label>
        <div class="row2">
          <label>Broker host<input type="text" id="mhost" placeholder="192.168.1.10"></label>
          <label>Port<input type="number" id="mport" value="1883" min="1" max="65535"></label>
        </div>
        <div class="row2">
          <label>Username <small>(optional)</small><input type="text" id="muser" autocomplete="off"></label>
          <label>Password<input type="password" id="mpass" autocomplete="new-password"></label>
        </div>
        <div class="row2">
          <label>Base topic<input type="text" id="mtopic" placeholder="mycasita"></label>
          <label>Publish every (s)<input type="number" id="mint" value="60" min="5" max="3600"></label>
        </div>
        </div>
      </div>
      <div class="actions"><button type="submit" class="save">Save</button><span id="saveMsg"></span></div>
    </form>
  </div>
</div>

<script>
'use strict';
var HIST={temp:[],hum:[],interval:60};
var LOG=null, LOGAT=0, RANGE=3, UNIT='c', LAST=null;
var $=function(id){return document.getElementById(id)};
function C(n){return getComputedStyle(document.documentElement).getPropertyValue(n).trim()}
function ct(v){return UNIT==='f'?v*9/5+32:v}
function tunit(){return UNIT==='f'?'°F':'°C'}

function fmtUp(s){
  var d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);
  return (d?d+'d ':'')+(h?h+'h ':'')+m+'m';
}
function pad2(n){return (n<10?'0':'')+n}
function fmtT(ts){
  var d=new Date(ts*1000),hm=pad2(d.getHours())+':'+pad2(d.getMinutes());
  return RANGE<=24?hm:(d.getMonth()+1)+'/'+d.getDate()+' '+hm;
}
function setDot(el,color){el.style.background=color}

// series for a chart: pts [{x:epochSec,v}], gap threshold (s), resolution label
function seriesFor(kind){
  var nowS=Date.now()/1000;
  if(RANGE===3){
    var arr=kind==='t'?HIST.temp:HIST.hum,n=arr.length,out=[];
    for(var i=0;i<n;i++)if(arr[i]!=null)
      out.push({x:nowS-(n-1-i)*HIST.interval,v:kind==='t'?ct(arr[i]):arr[i]});
    return {pts:out,gap:HIST.interval*2.5,label:'1 point / min'};
  }
  if(!LOG)return {pts:[],gap:0,label:'loading…'};
  var cut=nowS-RANGE*3600,ix=kind==='t'?1:2,raw=[];
  for(var i=0;i<LOG.length;i++)if(LOG[i][0]>=cut)
    raw.push({x:LOG[i][0],v:kind==='t'?ct(LOG[i][ix]):LOG[i][ix]});
  var bucket=300,need=Math.ceil(RANGE*3600/360);
  if(need>300)bucket=Math.ceil(need/300)*300;
  var label=bucket===300?'5-min samples':(bucket/60)+'-min avg';
  if(bucket>300&&raw.length){
    var m={},order=[];
    for(var i=0;i<raw.length;i++){
      var b=Math.floor(raw[i].x/bucket);
      if(!m[b]){m[b]={s:0,c:0};order.push(b)}
      m[b].s+=raw[i].v;m[b].c++;
    }
    raw=order.map(function(b){return {x:b*bucket+bucket/2,v:m[b].s/m[b].c}});
  }
  return {pts:raw,gap:bucket*2.5,label:label};
}

function ticksFor(x0,x1){
  var span=x1-x0,out=[];
  if(span<=26*3600){
    var stepH=span<=4*3600?1:6,step=stepH*3600;
    var d=new Date(x0*1000);d.setMinutes(0,0,0);
    var t=d.getTime()/1000;
    while(t<x0||((new Date(t*1000)).getHours()%stepH)!==0)t+=3600;
    for(;t<=x1;t+=step)out.push(t);
  }else{
    var dayStep=span<=8*86400?1:2;
    var d=new Date(x0*1000);d.setHours(0,0,0,0);
    while(d.getTime()/1000<x0)d.setDate(d.getDate()+1);
    while(d.getTime()/1000<=x1){out.push(d.getTime()/1000);d.setDate(d.getDate()+dayStep)}
  }
  return out;
}
function fmtTick(ts){
  var d=new Date(ts*1000);
  return RANGE<=24?pad2(d.getHours())+':'+pad2(d.getMinutes()):(d.getMonth()+1)+'/'+d.getDate();
}

function Chart(cvId,tipId,emId,kind){
  var cv=$(cvId),tip=$(tipId),empty=$(emId),ctx=cv.getContext('2d');
  var hover=-1,S={pts:[],gap:0,label:''};
  var padL=38,padR=48,padT=12,padB=20;
  function unit(){return kind==='t'?tunit():'%'}
  function dec(){return kind==='t'?1:0}
  function draw(){
    S=seriesFor(kind);
    $(kind==='t'?'tres':'hres').textContent=S.label;
    var dpr=window.devicePixelRatio||1,W=cv.clientWidth,H=cv.clientHeight;
    if(cv.width!==W*dpr){cv.width=W*dpr;cv.height=H*dpr}
    ctx.setTransform(dpr,0,0,dpr,0,0);ctx.clearRect(0,0,W,H);
    var p=S.pts;
    if(p.length<2){
      empty.textContent=RANGE===3?'collecting data…':(LOG?'no logged data in range':'loading…');
      empty.style.display='flex';tip.style.display='none';return;
    }
    empty.style.display='none';
    var nowS=Date.now()/1000,x1=nowS,x0=nowS-RANGE*3600;
    var iw=W-padL-padR,ih=H-padT-padB;
    var lo=1e9,hi=-1e9;
    for(var i=0;i<p.length;i++){if(p[i].v<lo)lo=p[i].v;if(p[i].v>hi)hi=p[i].v}
    var span=Math.max(hi-lo,dec()?1:2),vpad=span*0.15;lo-=vpad;hi+=vpad;
    var steps=[0.2,0.5,1,2,5,10,20,25],step=steps[steps.length-1];
    for(var s=0;s<steps.length;s++){if((hi-lo)/steps[s]<=4.5){step=steps[s];break}}
    lo=Math.floor(lo/step)*step;hi=Math.ceil(hi/step)*step;
    var X=function(x){return padL+iw*(x-x0)/(x1-x0)};
    var Y=function(v){return padT+ih*(1-(v-lo)/(hi-lo))};
    ctx.font='11px system-ui';
    for(var v=lo;v<=hi+1e-9;v+=step){
      var y=Y(v);
      ctx.strokeStyle=C('--grid');ctx.lineWidth=1;
      ctx.beginPath();ctx.moveTo(padL,y);ctx.lineTo(W-padR,y);ctx.stroke();
      ctx.fillStyle=C('--muted');ctx.textAlign='right';ctx.textBaseline='middle';
      ctx.fillText(v.toFixed(step<1?1:0),padL-7,y);
    }
    ctx.fillStyle=C('--muted');ctx.textAlign='center';ctx.textBaseline='top';
    var tks=ticksFor(x0,x1);
    for(var i=0;i<tks.length;i++){
      var tx=X(tks[i]);
      ctx.strokeStyle=C('--axis');
      ctx.beginPath();ctx.moveTo(tx,H-padB);ctx.lineTo(tx,H-padB+3);ctx.stroke();
      ctx.fillText(fmtTick(tks[i]),tx,H-padB+6);
    }
    ctx.strokeStyle=C('--axis');ctx.lineWidth=1;
    ctx.beginPath();ctx.moveTo(padL,H-padB);ctx.lineTo(W-padR,H-padB);ctx.stroke();
    var col=C(kind==='t'?'--temp':'--hum');
    ctx.strokeStyle=col;ctx.lineWidth=2;ctx.lineJoin='round';ctx.beginPath();
    var prevX=null;
    for(var i=0;i<p.length;i++){
      if(prevX!==null&&p[i].x-prevX>S.gap)ctx.moveTo(X(p[i].x),Y(p[i].v));
      else if(prevX===null)ctx.moveTo(X(p[i].x),Y(p[i].v));
      else ctx.lineTo(X(p[i].x),Y(p[i].v));
      prevX=p[i].x;
    }
    ctx.stroke();
    var last=p[p.length-1];
    ctx.fillStyle=col;ctx.beginPath();ctx.arc(X(last.x),Y(last.v),3.5,0,7);ctx.fill();
    ctx.fillStyle=C('--ink');ctx.textAlign='left';ctx.textBaseline='middle';
    ctx.fillText(last.v.toFixed(dec())+unit(),X(last.x)+8,Y(last.v));
    if(hover>=0&&hover<p.length){
      var hp=p[hover];
      ctx.strokeStyle=C('--axis');ctx.lineWidth=1;
      ctx.beginPath();ctx.moveTo(X(hp.x),padT);ctx.lineTo(X(hp.x),H-padB);ctx.stroke();
      ctx.fillStyle=col;ctx.beginPath();ctx.arc(X(hp.x),Y(hp.v),4.5,0,7);ctx.fill();
      ctx.strokeStyle=C('--surface');ctx.lineWidth=2;
      ctx.beginPath();ctx.arc(X(hp.x),Y(hp.v),4.5,0,7);ctx.stroke();
      tip.innerHTML=hp.v.toFixed(dec())+unit()+' <small>'+fmtT(hp.x)+'</small>';
      tip.style.display='block';
      tip.style.left=Math.min(Math.max(X(hp.x),60),W-60)+'px';
      tip.style.top=(Y(hp.v)-6)+'px';
    }else tip.style.display='none';
  }
  function locate(e){
    var p=S.pts;if(!p.length)return;
    var r=cv.getBoundingClientRect(),px=(e.touches?e.touches[0].clientX:e.clientX)-r.left;
    var nowS=Date.now()/1000,x0=nowS-RANGE*3600,iw=cv.clientWidth-padL-padR;
    var xt=x0+(px-padL)/iw*(RANGE*3600);
    var best=0,bd=1e18;
    for(var i=0;i<p.length;i++){var d=Math.abs(p[i].x-xt);if(d<bd){bd=d;best=i}}
    hover=best;draw();
  }
  cv.addEventListener('mousemove',locate);
  cv.addEventListener('touchstart',locate);
  cv.addEventListener('touchmove',locate);
  cv.addEventListener('mouseleave',function(){hover=-1;draw()});
  window.addEventListener('resize',draw);
  this.draw=draw;
}

var tChart=new Chart('tc','tct','tce','t');
var hChart=new Chart('hc','hct','hce','h');
function drawAll(){tChart.draw();hChart.draw()}

function renderStatus(s){
  if(!s)return;
  if(s.ok){
    $('tv').textContent=ct(s.temp).toFixed(1);
    $('hv').textContent=Math.round(s.hum);
    $('tsub').textContent=$('hsub').textContent='updated just now';
  }else{
    $('tsub').textContent=$('hsub').textContent='sensor read failed';
  }
  $('tunit').textContent=tunit();
  $('host').textContent=s.host;
  if(s.name){$('ttl').textContent=s.name;document.title=s.name}
  $('fw').textContent='MyCasita v'+s.version+' · free heap '+Math.round(s.heap/1024)+' kB';
  $('wifiTxt').textContent='WiFi '+s.rssi+' dBm';
  setDot($('wifiDot'),s.rssi>-75?C('--good'):C('--warn'));
  var m=s.mqtt;
  if(!m.enabled){$('mqttTxt').textContent='MQTT off';setDot($('mqttDot'),C('--muted'))}
  else if(m.connected){$('mqttTxt').textContent='MQTT connected';setDot($('mqttDot'),C('--good'))}
  else{$('mqttTxt').textContent='MQTT connecting…';setDot($('mqttDot'),C('--warn'))}
  $('upTxt').textContent='Uptime '+fmtUp(s.uptime);
}
function pollStatus(){
  fetch('/api/status').then(function(r){return r.json()}).then(function(s){
    LAST=s;renderStatus(s);
  }).catch(function(){
    $('tsub').textContent=$('hsub').textContent='device unreachable';
  });
}
function pollHistory(){
  fetch('/api/history').then(function(r){return r.json()}).then(function(h){
    HIST=h;if(RANGE===3)drawAll();
  }).catch(function(){});
}
function fetchLog(force){
  if(!force&&LOG&&Date.now()-LOGAT<240000){drawAll();return}
  fetch('/api/log').then(function(r){return r.json()}).then(function(d){
    LOG=d;LOGAT=Date.now();drawAll();
  }).catch(function(){});
}

$('ranges').addEventListener('click',function(e){
  var b=e.target.closest('button');if(!b)return;
  RANGE=+b.dataset.r;
  var bs=$('ranges').querySelectorAll('button');
  for(var i=0;i<bs.length;i++)bs[i].classList.toggle('on',bs[i]===b);
  if(RANGE!==3)fetchLog(false);
  drawAll();
});

// ---- settings modal ----
function openModal(){$('overlay').classList.add('open');loadCfg()}
function closeModal(){$('overlay').classList.remove('open')}
$('gearBtn').addEventListener('click',openModal);
$('closeBtn').addEventListener('click',closeModal);
$('overlay').addEventListener('click',function(e){if(e.target===$('overlay'))closeModal()});
document.addEventListener('keydown',function(e){if(e.key==='Escape')closeModal()});

$('unitSeg').addEventListener('click',function(e){
  var b=e.target.closest('button');if(!b)return;
  UNIT=b.dataset.u;
  try{localStorage.setItem('unit',UNIT)}catch(x){}
  var bs=$('unitSeg').querySelectorAll('button');
  for(var i=0;i<bs.length;i++)bs[i].classList.toggle('on',bs[i]===b);
  renderStatus(LAST);drawAll();
});

function loadCfg(){
  fetch('/api/config').then(function(r){return r.json()}).then(function(c){
    $('dname').value=c.name||'';
    $('men').checked=c.enabled;$('mhost').value=c.host;$('mport').value=c.port;
    $('muser').value=c.user;$('mtopic').value=c.topic;$('mint').value=c.interval;
    $('mpass').placeholder=c.hasPass?'(unchanged)':'';
  });
}
function saveCfg(e){
  e.preventDefault();
  var body={name:$('dname').value.trim(),
    enabled:$('men').checked,host:$('mhost').value.trim(),
    port:+$('mport').value||1883,user:$('muser').value.trim(),
    pass:$('mpass').value,topic:$('mtopic').value.trim()||'mycasita',
    interval:+$('mint').value||60};
  $('saveMsg').textContent='saving…';
  fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},
    body:JSON.stringify(body)})
    .then(function(r){return r.json()})
    .then(function(res){
      $('mpass').value='';
      if(res.reboot){
        $('saveMsg').textContent='saved — device restarting…';
        setTimeout(function(){location.reload()},9000);
      }else{
        $('saveMsg').textContent='saved ✓';
        setTimeout(function(){$('saveMsg').textContent=''},4000);loadCfg();
      }
    })
    .catch(function(){$('saveMsg').textContent='save failed'});
  return false;
}

$('csv').addEventListener('click',function(e){
  e.preventDefault();
  fetch('/api/log').then(function(r){return r.json()}).then(function(d){
    var rows='timestamp,temperature_c,humidity_pct\n';
    for(var i=0;i<d.length;i++)
      rows+=new Date(d[i][0]*1000).toISOString()+','+d[i][1]+','+d[i][2]+'\n';
    var a=document.createElement('a');
    a.href=URL.createObjectURL(new Blob([rows],{type:'text/csv'}));
    a.download='mycasita_log.csv';a.click();
  });
});

// ---- theme ----
function applyTheme(t){
  document.documentElement.dataset.theme=t;
  try{localStorage.setItem('theme',t)}catch(e){}
  $('themeBtn').textContent=t==='dark'?'☀ Day':'☾ Night';
  drawAll();
}
var savedTheme,savedUnit;
try{savedTheme=localStorage.getItem('theme');savedUnit=localStorage.getItem('unit')}catch(e){}
if(savedUnit==='f'){
  UNIT='f';
  var ub=$('unitSeg').querySelectorAll('button');
  for(var i=0;i<ub.length;i++)ub[i].classList.toggle('on',ub[i].dataset.u==='f');
}
applyTheme(savedTheme||(matchMedia('(prefers-color-scheme: light)').matches?'light':'dark'));
$('themeBtn').addEventListener('click',function(){
  applyTheme(document.documentElement.dataset.theme==='dark'?'light':'dark');
});

pollStatus();pollHistory();
setInterval(pollStatus,5000);
setInterval(pollHistory,60000);
setInterval(function(){if(RANGE!==3)fetchLog(true);else drawAll()},300000);
setInterval(drawAll,30000);
</script>
</body>
</html>
)HTML";
