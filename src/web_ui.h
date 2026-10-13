#pragma once
#include <pgmspace.h>

// Single-page UI served from flash. Self-contained: no external assets. The
// only off-device request is the city search in Settings, which the browser
// sends to Open-Meteo's geocoding API.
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
  --temp:#d95926; --hum:#3987e5; --dew:#22a68e; --out:#a3a29b; --ev:#fab219;
  --night:rgba(140,150,255,0.07);
  --tipbg:#0d0d0dee;
  --good:#0ca30c; --warn:#fab219; --crit:#d03b3b;
}
:root[data-theme="light"]{
  color-scheme:light;
  --page:#f9f9f7; --surface:#fcfcfb;
  --ink:#0b0b0b; --ink-2:#52514e; --muted:#898781;
  --grid:#e1e0d9; --axis:#c3c2b7; --ring:rgba(11,11,11,0.10);
  --temp:#eb6834; --hum:#2a78d6; --dew:#13907a; --out:#76756f; --ev:#c98a00;
  --night:rgba(40,50,120,0.07);
  --tipbg:#fcfcfbee;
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
.tiles{display:grid;grid-template-columns:repeat(3,1fr);gap:14px}
.tile .lbl{display:flex;align-items:center;gap:8px;color:var(--ink-2);font-size:13px}
.swatch{width:10px;height:10px;border-radius:3px;flex:none}
.tile .val{font-size:40px;font-weight:600;line-height:1.15;margin-top:6px}
.tile .val small{font-size:19px;color:var(--ink-2);font-weight:500;margin-left:2px}
.tile .sub{color:var(--muted);font-size:12px}
.chips{display:flex;flex-wrap:wrap;gap:8px}
.chip{display:flex;align-items:center;gap:7px;background:var(--surface);
  border:1px solid var(--ring);border-radius:999px;padding:5px 12px;
  font-size:12.5px;color:var(--ink-2)}
.dot{width:8px;height:8px;border-radius:50%;flex:none;background:var(--muted)}
.tbar{display:flex;justify-content:space-between;align-items:center;gap:8px;flex-wrap:wrap}
.seg{display:flex;gap:6px;flex-wrap:wrap}
.seg button{background:var(--surface);border:1px solid var(--ring);border-radius:8px;
  color:var(--ink-2);padding:6px 12px;font:inherit;font-size:13px;cursor:pointer}
.seg button.on{color:var(--ink);border-color:var(--hum);font-weight:650}
#addEv{border-color:var(--ev);color:var(--ink);padding:6px 14px;border-radius:8px;font-size:13px}
h2{font-size:13px;font-weight:600;color:var(--ink-2);margin-bottom:2px}
.chart-head{display:flex;justify-content:space-between;align-items:baseline;gap:10px}
.chart-head span{color:var(--muted);font-size:12px}
.chart-head .lg{flex:1;display:flex;gap:12px}
.key{display:inline-flex;align-items:center;gap:5px}
.key i{display:inline-block;width:16px;border-top:2px solid var(--muted)}
.key i.dash{border-top-style:dashed;border-color:var(--out)}
.cwrap{position:relative;margin-top:8px}
canvas{width:100%;height:150px;display:block;touch-action:pan-y;
  -webkit-touch-callout:none;-webkit-user-select:none;user-select:none}
.tip{position:absolute;pointer-events:none;background:var(--tipbg);border:1px solid var(--ring);
  border-radius:8px;padding:5px 9px;font-size:12.5px;white-space:nowrap;display:none;
  transform:translate(-50%,-115%);color:var(--ink);max-width:90%;overflow:hidden;text-overflow:ellipsis}
.tip small{color:var(--muted)}
.empty{position:absolute;inset:0;display:flex;align-items:center;justify-content:center;
  color:var(--muted);font-size:13px;pointer-events:none}
.verdict{margin-top:8px;font-size:12.5px;color:var(--ink-2)}
.evlist{display:grid;gap:2px;margin-top:6px}
.evrow{display:grid;grid-template-columns:auto 1fr auto auto;gap:10px;align-items:baseline;
  padding:6px 0;border-top:1px solid var(--grid);font-size:13.5px}
.evrow:first-child{border-top:0}
.evrow .when{color:var(--muted);font-size:12px;font-variant-numeric:tabular-nums}
.evrow .what{overflow-wrap:anywhere}
.evrow.sun .what{color:var(--muted)}
.sunsw{display:flex;align-items:center;gap:6px;font-size:12px;color:var(--muted);cursor:pointer}
.sunsw input{accent-color:var(--hum)}
.lnk{background:none;border:0;color:var(--ink-2);font:inherit;font-size:12px;cursor:pointer;
  padding:0 2px;text-decoration:underline}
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
.row11{display:grid;grid-template-columns:1fr 1fr;gap:10px}
.search{display:flex;gap:8px;align-items:end}
.search label{flex:1}
label{display:grid;gap:4px;font-size:12.5px;color:var(--ink-2)}
input[type=text],input[type=number],input[type=password],input[type=datetime-local]{
  background:var(--page);border:1px solid var(--ring);border-radius:8px;
  color:var(--ink);padding:8px 10px;font:inherit;font-size:14px;width:100%}
input:focus{outline:2px solid var(--hum);outline-offset:-1px}
.locres{display:grid;gap:4px}
.locres button{text-align:left;background:var(--page);border:1px solid var(--ring);border-radius:8px;
  color:var(--ink);padding:7px 10px;font:inherit;font-size:13px;cursor:pointer}
.locres button small{color:var(--muted)}
.switch{display:flex;align-items:center;gap:10px;font-size:14px;color:var(--ink)}
.switch input{width:18px;height:18px;accent-color:var(--hum)}
.actions{display:flex;align-items:center;gap:12px;margin-top:2px}
.save{background:var(--hum);border:0;border-radius:8px;color:#fff;
  padding:9px 18px;font:inherit;font-weight:600;cursor:pointer}
.save:active{filter:brightness(.85)}
.del{background:none;border:1px solid var(--crit);border-radius:8px;color:var(--crit);
  padding:8px 14px;font:inherit;font-size:14px;cursor:pointer}
#saveMsg,#evMsg,#locMsg{font-size:13px;color:var(--muted)}
footer{display:flex;justify-content:space-between;gap:10px;color:var(--muted);font-size:12px;padding:0 4px}
footer a{color:var(--ink-2)}
@media(max-width:600px){.tiles{grid-template-columns:1fr 1fr}.tiles .dewt{grid-column:span 2}}
@media(max-width:460px){.tiles{grid-template-columns:1fr}.tiles .dewt{grid-column:auto}
  .row2,.row11{grid-template-columns:1fr}}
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
    <div class="card tile dewt">
      <div class="lbl"><span class="swatch" style="background:var(--dew)"></span>Dew point</div>
      <div class="val"><span id="dv">–</span><small id="dunit">°C</small></div>
      <div class="sub" id="dsub">waiting for reading…</div>
    </div>
  </div>

  <div class="chips">
    <span class="chip"><span class="dot" id="wifiDot"></span><span id="wifiTxt">WiFi</span></span>
    <span class="chip"><span class="dot" id="mqttDot"></span><span id="mqttTxt">MQTT</span></span>
    <span class="chip"><span class="dot" id="outDot"></span><span id="outTxt">Outdoor</span></span>
    <span class="chip"><span class="dot"></span><span id="upTxt">Uptime –</span></span>
  </div>

  <div class="tbar">
    <div class="seg" id="ranges">
      <button data-r="3" class="on">3 h</button>
      <button data-r="24">24 h</button>
      <button data-r="72">3 d</button>
      <button data-r="168">1 w</button>
      <button data-r="336">2 w</button>
      <button data-r="720">30 d</button>
      <button data-r="0">All</button>
    </div>
    <button id="addEv" class="chipbtn" type="button" title="add an event at the current time">+ Event</button>
  </div>

  <div class="card">
    <div class="chart-head"><h2>Temperature</h2><span class="lg" id="tlg"></span><span id="tres">1 point / min</span></div>
    <div class="cwrap"><canvas id="tc"></canvas><div class="tip" id="tct"></div>
      <div class="empty" id="tce">collecting data…</div></div>
  </div>

  <div class="card">
    <div class="chart-head"><h2>Humidity</h2><span class="lg" id="hlg"></span><span id="hres">1 point / min</span></div>
    <div class="cwrap"><canvas id="hc"></canvas><div class="tip" id="hct"></div>
      <div class="empty" id="hce">collecting data…</div></div>
  </div>

  <div class="card">
    <div class="chart-head"><h2>Dew point</h2><span class="lg" id="dlg"></span><span id="dres">1 point / min</span></div>
    <div class="cwrap"><canvas id="dc"></canvas><div class="tip" id="dct"></div>
      <div class="empty" id="dce">collecting data…</div></div>
    <div class="verdict" id="verdict"></div>
  </div>

  <div class="card">
    <div class="chart-head"><h2>Events</h2><span id="evCount" style="flex:1"></span>
      <label class="sunsw" id="sunSwL"><input type="checkbox" id="sunSw">show sunrise/sunset</label></div>
    <div class="evlist" id="evList"></div>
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
      <div class="note">Display only — the API and MQTT always use °C.</div>
    </div>

    <form id="cfg" onsubmit="return saveCfg(event)">
      <div class="section">
        <h3>Device</h3>
        <label>Device name<input type="text" id="dname" placeholder="mycasita" maxlength="24"></label>
        <div class="note">Used for the .local address, OTA and the setup hotspot.
          Saving a new name restarts the device.</div>
      </div>
      <div class="section">
        <h3>Outdoor location</h3>
        <div style="display:grid;gap:10px">
        <div class="search">
          <label>Search city<input type="text" id="locQ" placeholder="e.g. Tampa" autocomplete="off"></label>
          <button type="button" class="chipbtn" id="locGo" style="padding:8px 14px;border-radius:8px">Search</button>
        </div>
        <div class="locres" id="locRes"></div>
        <span id="locMsg"></span>
        <div class="row11">
          <label>Latitude<input type="number" id="lat" step="any" min="-90" max="90" placeholder="27.9506"></label>
          <label>Longitude<input type="number" id="lon" step="any" min="-180" max="180" placeholder="-82.4572"></label>
        </div>
        <label>Label <small>(optional)</small><input type="text" id="place" maxlength="48" placeholder="Tampa, Florida"></label>
        </div>
        <div class="note">Outdoor temperature and humidity come from Open-Meteo every 15 min.
          Clear latitude and longitude to turn this off.</div>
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

<div class="overlay" id="evOverlay">
  <div class="modal" role="dialog" aria-label="Event">
    <div class="mhead"><h2 id="evTitle">Add event</h2>
      <button class="x" id="evClose" type="button" aria-label="close">✕</button></div>
    <form id="evForm" onsubmit="return saveEv(event)" style="margin-top:12px">
      <label>When<input type="datetime-local" id="evTs" step="60" required></label>
      <label>What happened<input type="text" id="evText" maxlength="100" required
        placeholder="installed dehumidifier, set to 50%"></label>
      <div class="actions"><button type="submit" class="save">Save</button>
        <button type="button" class="del" id="evDel">Delete</button><span id="evMsg"></span></div>
    </form>
  </div>
</div>

<script>
'use strict';
var HIST={temp:[],hum:[],dew:[],interval:60};
var LOG=null, LOGFROM=Infinity, LOGAT=0, LOGREQ=0, RANGE=3, UNIT='c', LAST=null, CFG=null;
var EVENTS=[], SUN=[];  // user events; generated sunrise/sunset (night shading only)
var $=function(id){return document.getElementById(id)};
function C(n){return getComputedStyle(document.documentElement).getPropertyValue(n).trim()}
function ct(v){return UNIT==='f'?v*9/5+32:v}
function tunit(){return UNIT==='f'?'°F':'°C'}
function hdec(){return LAST&&LAST.sensor&&LAST.sensor!=='DHT11'?1:0}
function esc(s){return String(s).replace(/[&<>"]/g,function(c){return {'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]})}
function getJSON(u){return fetch(u).then(function(r){if(!r.ok)throw r;return r.json()})}
function sendJSON(method,u,body){
  return fetch(u,{method:method,headers:{'Content-Type':'application/json'},
    body:body?JSON.stringify(body):undefined})
    .then(function(r){return r.json().catch(function(){return {}}).then(function(d){d.status=r.status;d.httpOk=r.ok;return d})});
}

function fmtUp(s){
  var d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);
  return (d?d+'d ':'')+(h?h+'h ':'')+m+'m';
}
function pad2(n){return (n<10?'0':'')+n}
function short(){return RANGE&&RANGE<=24}
function fmtT(ts){
  var d=new Date(ts*1000),hm=pad2(d.getHours())+':'+pad2(d.getMinutes());
  return short()?hm:(d.getMonth()+1)+'/'+d.getDate()+' '+hm;
}
function fmtFull(ts){var d=new Date(ts*1000);return (d.getMonth()+1)+'/'+d.getDate()+'/'+d.getFullYear()+' '+pad2(d.getHours())+':'+pad2(d.getMinutes())}
function setDot(el,color){el.style.background=color}

// visible time span in seconds; All = from the first logged sample
function spanS(){
  if(RANGE)return RANGE*3600;
  var s=LOG&&LOG.length?Date.now()/1000-LOG[0][0]:86400;
  return Math.max(s,3600);
}

// series for a chart: inside + outside {pts:[{x:epochSec,v}], gap (s)}, resolution label.
// Log rows: [ts,temp,hum,dew,out_temp,out_hum,out_dew]
var KIX={t:1,h:2,d:3}, KHIST={t:'temp',h:'hum',d:'dew'};
function bucketize(raw,bucket){
  if(bucket<=300||!raw.length)return raw;
  var m={},order=[];
  for(var i=0;i<raw.length;i++){
    var b=Math.floor(raw[i].x/bucket);
    if(!m[b]){m[b]={s:0,c:0};order.push(b)}
    m[b].s+=raw[i].v;m[b].c++;
  }
  return order.map(function(b){return {x:b*bucket+bucket/2,v:m[b].s/m[b].c}});
}
function seriesFor(kind){
  var nowS=Date.now()/1000,cut=nowS-spanS(),ix=KIX[kind];
  var cv=kind==='h'?function(v){return v}:ct,ins=[],out=[];
  if(LOG)for(var i=0;i<LOG.length;i++){
    var r=LOG[i];if(r[0]<cut)continue;
    if(RANGE!==3&&r[ix]!=null)ins.push({x:r[0],v:cv(r[ix])});
    if(r[ix+3]!=null)out.push({x:r[0],v:cv(r[ix+3])});
  }
  if(RANGE===3){
    var arr=HIST[KHIST[kind]]||[],n=arr.length;
    for(var i=0;i<n;i++)if(arr[i]!=null)
      ins.push({x:nowS-(n-1-i)*HIST.interval,v:cv(arr[i])});
    return {ins:{pts:ins,gap:HIST.interval*2.5},out:{pts:out,gap:750},label:'1 point / min'};
  }
  if(!LOG)return {ins:{pts:[],gap:0},out:{pts:[],gap:0},label:'loading…'};
  var bucket=300,need=Math.ceil(spanS()/360);
  if(need>300)bucket=Math.ceil(need/300)*300;
  var label=bucket===300?'5-min samples':bucket%3600===0?(bucket/3600)+'-h avg':(bucket/60)+'-min avg';
  return {ins:{pts:bucketize(ins,bucket),gap:bucket*2.5},
          out:{pts:bucketize(out,bucket),gap:bucket*2.5},label:label};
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
    var days=span/86400,steps=[1,2,3,5,7,10,14,30],dayStep=30;
    for(var s=0;s<steps.length;s++){if(days/steps[s]<=9){dayStep=steps[s];break}}
    var d=new Date(x0*1000);d.setHours(0,0,0,0);
    while(d.getTime()/1000<x0)d.setDate(d.getDate()+1);
    while(d.getTime()/1000<=x1){out.push(d.getTime()/1000);d.setDate(d.getDate()+dayStep)}
  }
  return out;
}
function fmtTick(ts){
  var d=new Date(ts*1000);
  return short()?pad2(d.getHours())+':'+pad2(d.getMinutes()):(d.getMonth()+1)+'/'+d.getDate();
}

// Night intervals [from,to] clipped to [x0,x1] from the sorted sun events.
function nightBands(x0,x1){
  var out=[],start=null;
  for(var i=0;i<SUN.length;i++){
    var e=SUN[i];
    if(e.kind==='sunset')start=e.ts;
    else if(e.kind==='sunrise'){if(start!==null||!out.length)out.push([start===null?-Infinity:start,e.ts]);start=null}
  }
  if(start!==null)out.push([start,Infinity]);
  return out.filter(function(b){return b[1]>x0&&b[0]<x1})
    .map(function(b){return [Math.max(b[0],x0),Math.min(b[1],x1)]});
}

var CHARTS=[], lastPress=0;
function Chart(cvId,tipId,emId,kind){
  var cv=$(cvId),tip=$(tipId),empty=$(emId),ctx=cv.getContext('2d');
  var hover=-1,hoverEv=-1,hoverSun=-1,S=null,G=null;
  var padL=38,padR=48,padT=16,padB=20;
  function unit(){return kind==='h'?'%':tunit()}
  function dec(){return kind==='h'?hdec():1}
  function draw(){
    S=seriesFor(kind);
    $(kind+'res').textContent=S.label;
    var lg=$(kind+'lg');
    lg.innerHTML=S.out.pts.length?'<span class="key"><i style="border-color:'+C(kind==='t'?'--temp':kind==='h'?'--hum':'--dew')+
      '"></i>inside</span><span class="key"><i class="dash"></i>outside</span>':'';
    paint();
  }
  function primary(){return S.ins.pts.length?S.ins:S.out}
  function paint(){
    if(!S)return;
    var dpr=window.devicePixelRatio||1,W=cv.clientWidth,H=cv.clientHeight;
    if(cv.width!==W*dpr){cv.width=W*dpr;cv.height=H*dpr}
    ctx.setTransform(dpr,0,0,dpr,0,0);ctx.clearRect(0,0,W,H);
    var all=S.ins.pts.concat(S.out.pts);
    if(all.length<2){
      empty.textContent=RANGE===3&&!S.ins.pts.length?'collecting data…':(LOG?'no logged data in range':'loading…');
      empty.style.display='flex';tip.style.display='none';G=null;return;
    }
    empty.style.display='none';
    var nowS=Date.now()/1000,x1=nowS,x0=nowS-spanS();
    var iw=W-padL-padR,ih=H-padT-padB;
    var lo=1e9,hi=-1e9;
    for(var i=0;i<all.length;i++){if(all[i].v<lo)lo=all[i].v;if(all[i].v>hi)hi=all[i].v}
    var span=Math.max(hi-lo,dec()?1:2),vpad=span*0.15;lo-=vpad;hi+=vpad;
    var steps=[0.2,0.5,1,2,5,10,20,25],step=steps[steps.length-1];
    for(var s=0;s<steps.length;s++){if((hi-lo)/steps[s]<=4.5){step=steps[s];break}}
    lo=Math.floor(lo/step)*step;hi=Math.ceil(hi/step)*step;
    if(kind==='h'){lo=Math.max(lo,0);hi=Math.min(hi,100)}  // %RH can't leave 0-100
    var X=function(x){return padL+iw*(x-x0)/(x1-x0)};
    var Y=function(v){return padT+ih*(1-(v-lo)/(hi-lo))};
    G={x0:x0,x1:x1,iw:iw,X:X};
    ctx.fillStyle=C('--night');
    var nb=nightBands(x0,x1);
    for(var i=0;i<nb.length;i++)ctx.fillRect(X(nb[i][0]),padT,X(nb[i][1])-X(nb[i][0]),ih);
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
    // events: dashed line + marker at the top
    var evc=C('--ev');
    for(var i=0;i<EVENTS.length;i++){
      var e=EVENTS[i];if(e.ts<x0||e.ts>x1)continue;
      var ex=X(e.ts),on=i===hoverEv;
      ctx.strokeStyle=evc;ctx.globalAlpha=on?1:0.7;ctx.lineWidth=on?1.5:1;ctx.setLineDash([3,3]);
      ctx.beginPath();ctx.moveTo(ex,padT);ctx.lineTo(ex,H-padB);ctx.stroke();
      ctx.setLineDash([]);ctx.globalAlpha=1;ctx.fillStyle=evc;
      ctx.beginPath();ctx.moveTo(ex-5,padT-9);ctx.lineTo(ex+5,padT-9);ctx.lineTo(ex,padT-2);ctx.closePath();ctx.fill();
    }
    var col=C(kind==='t'?'--temp':kind==='h'?'--hum':'--dew');
    function line(sr,color,dashed){
      var p=sr.pts;if(!p.length)return;
      ctx.strokeStyle=color;ctx.lineWidth=dashed?1.5:2;ctx.lineJoin='round';
      ctx.setLineDash(dashed?[5,4]:[]);ctx.beginPath();
      var prevX=null;
      for(var i=0;i<p.length;i++){
        if(prevX===null||p[i].x-prevX>sr.gap)ctx.moveTo(X(p[i].x),Y(p[i].v));
        else ctx.lineTo(X(p[i].x),Y(p[i].v));
        prevX=p[i].x;
      }
      ctx.stroke();ctx.setLineDash([]);
    }
    line(S.out,C('--out'),true);
    line(S.ins,col,false);
    var pr=primary(),pcol=pr===S.ins?col:C('--out'),p=pr.pts;
    var last=p[p.length-1];
    ctx.fillStyle=pcol;ctx.beginPath();ctx.arc(X(last.x),Y(last.v),3.5,0,7);ctx.fill();
    ctx.fillStyle=C('--ink');ctx.textAlign='left';ctx.textBaseline='middle';
    ctx.fillText(last.v.toFixed(dec())+unit(),X(last.x)+8,Y(last.v));
    if(hoverEv>=0&&hoverEv<EVENTS.length){
      var e=EVENTS[hoverEv];
      tip.innerHTML=esc(e.text)+' <small>'+fmtFull(e.ts)+'</small>';
      tip.style.display='block';
      tip.style.left=Math.min(Math.max(X(e.ts),90),W-90)+'px';
      tip.style.top=(padT+30)+'px';
    }else if(hoverSun>=0&&hoverSun<SUN.length){
      var se=SUN[hoverSun],hm=new Date(se.ts*1000);
      tip.innerHTML=(se.kind==='sunrise'?'☀ Sunrise ':'☾ Sunset ')+pad2(hm.getHours())+':'+pad2(hm.getMinutes())+
        (short()?'':' <small>'+(hm.getMonth()+1)+'/'+hm.getDate()+'</small>');
      tip.style.display='block';
      tip.style.left=Math.min(Math.max(X(se.ts),70),W-70)+'px';
      tip.style.top=(padT+30)+'px';
    }else if(hover>=0&&hover<p.length){
      var hp=p[hover];
      ctx.strokeStyle=C('--axis');ctx.lineWidth=1;
      ctx.beginPath();ctx.moveTo(X(hp.x),padT);ctx.lineTo(X(hp.x),H-padB);ctx.stroke();
      ctx.fillStyle=pcol;ctx.beginPath();ctx.arc(X(hp.x),Y(hp.v),4.5,0,7);ctx.fill();
      ctx.strokeStyle=C('--surface');ctx.lineWidth=2;
      ctx.beginPath();ctx.arc(X(hp.x),Y(hp.v),4.5,0,7);ctx.stroke();
      var extra='';
      if(pr===S.ins&&S.out.pts.length){
        var o=nearest(S.out.pts,hp.x);
        if(o&&Math.abs(o.x-hp.x)<=S.out.gap)extra=' · outside '+o.v.toFixed(dec())+unit();
      }else if(pr===S.out)extra=' · outside';
      tip.innerHTML=hp.v.toFixed(dec())+unit()+' <small>'+fmtT(hp.x)+extra+'</small>';
      tip.style.display='block';
      tip.style.left=Math.min(Math.max(X(hp.x),80),W-80)+'px';
      tip.style.top=(Y(hp.v)-6)+'px';
    }else tip.style.display='none';
  }
  function nearest(p,x){
    var best=null,bd=1e18;
    for(var i=0;i<p.length;i++){var d=Math.abs(p[i].x-x);if(d<bd){bd=d;best=p[i]}}
    return best;
  }
  function pxOf(e){var t=e.touches?e.touches[0]:e;return t.clientX-cv.getBoundingClientRect().left}
  function evAt(px){
    if(!G)return -1;
    for(var i=0;i<EVENTS.length;i++){
      var e=EVENTS[i];
      if(e.ts>=G.x0&&e.ts<=G.x1&&Math.abs(G.X(e.ts)-px)<=6)return i;
    }
    return -1;
  }
  function sunAt(px){
    if(!G)return -1;
    for(var i=0;i<SUN.length;i++){
      var e=SUN[i];
      if(e.ts>=G.x0&&e.ts<=G.x1&&Math.abs(G.X(e.ts)-px)<=3)return i;
    }
    return -1;
  }
  function tsAt(px){
    if(!G)return Date.now()/1000;
    var t=G.x0+(px-padL)/G.iw*(G.x1-G.x0);
    return Math.max(G.x0,Math.min(G.x1,t));
  }
  function locate(e){
    if(!S||!G)return;
    var px=pxOf(e);
    hoverEv=evAt(px);hover=-1;
    hoverSun=hoverEv<0?sunAt(px):-1;
    if(hoverEv<0&&hoverSun<0){
      var p=primary().pts,xt=tsAt(px),bd=1e18;
      for(var i=0;i<p.length;i++){var d=Math.abs(p[i].x-xt);if(d<bd){bd=d;hover=i}}
    }
    cv.style.cursor=hoverEv>=0?'pointer':'crosshair';
    paint();
  }
  // right-click / long-press: edit the event under the pointer, else add one there
  function pressAt(px){
    if(Date.now()-lastPress<800)return;
    lastPress=Date.now();
    var i=evAt(px);
    if(i>=0)openEvent(EVENTS[i]);else openEvent(null,tsAt(px));
  }
  var lp=null;
  function lpCancel(){if(lp){clearTimeout(lp.timer)}}
  cv.addEventListener('mousemove',locate);
  cv.addEventListener('mouseleave',function(){hover=-1;hoverEv=-1;hoverSun=-1;paint()});
  cv.addEventListener('click',function(e){var i=evAt(pxOf(e));if(i>=0)openEvent(EVENTS[i])});
  cv.addEventListener('contextmenu',function(e){e.preventDefault();pressAt(pxOf(e))});
  cv.addEventListener('touchstart',function(e){
    locate(e);lpCancel();
    var t=e.touches[0],px=pxOf(e);
    lp={sx:t.clientX,sy:t.clientY,fired:false};
    lp.timer=setTimeout(function(){lp.fired=true;pressAt(px)},600);
  },{passive:true});
  cv.addEventListener('touchmove',function(e){
    locate(e);var t=e.touches[0];
    if(lp&&Math.abs(t.clientX-lp.sx)+Math.abs(t.clientY-lp.sy)>10)lpCancel();
  },{passive:true});
  cv.addEventListener('touchend',function(e){lpCancel();if(lp&&lp.fired)e.preventDefault()});
  cv.addEventListener('touchcancel',lpCancel);
  window.addEventListener('resize',draw);
  this.draw=draw;
}

CHARTS=[new Chart('tc','tct','tce','t'),new Chart('hc','hct','hce','h'),new Chart('dc','dct','dce','d')];
function drawAll(){for(var i=0;i<CHARTS.length;i++)CHARTS[i].draw()}

function verdict(s){
  var el=$('verdict');
  if(!s||s.dew==null){el.textContent='';return}
  var o=s.outdoor;
  if(!o||o.dew==null){
    el.textContent=CFG&&CFG.lat!=null?'Waiting for outdoor conditions…':
      'Set a location in Settings to compare with the outdoor dew point.';
    return;
  }
  var d=s.dew-o.dew,dd=Math.abs(UNIT==='f'?d*9/5:d).toFixed(1)+'°';
  if(d>1)el.textContent='Outside air is drier (dew point '+dd+' lower) — ventilating helps.';
  else if(d<-1)el.textContent='Outside air is wetter (dew point '+dd+' higher) — keep closed, dehumidify.';
  else el.textContent='Inside and outside dew points are within 1 °C — ventilating won\'t change much.';
}

function renderStatus(s){
  if(!s)return;
  var o=s.outdoor;
  if(s.ok){
    $('tv').textContent=ct(s.temp).toFixed(1);
    $('hv').textContent=s.hum.toFixed(hdec());
    $('dv').textContent=s.dew!=null?ct(s.dew).toFixed(1):'–';
    if(o){
      $('tsub').textContent='outside '+ct(o.temp).toFixed(1)+tunit();
      $('hsub').textContent='outside '+o.hum.toFixed(0)+'%';
      $('dsub').textContent=o.dew!=null?'outside '+ct(o.dew).toFixed(1)+tunit():'outside –';
    }else $('tsub').textContent=$('hsub').textContent=$('dsub').textContent='updated just now';
  }else{
    $('tsub').textContent=$('hsub').textContent=$('dsub').textContent='sensor read failed';
  }
  $('tunit').textContent=$('dunit').textContent=tunit();
  $('host').textContent=s.host;
  if(s.name){$('ttl').textContent=s.name;document.title=s.name}
  var fsPct=s.fs&&s.fs.total?' · flash '+Math.round(s.fs.used*100/s.fs.total)+'%':'';
  $('fw').textContent='MyCasita v'+s.version+(s.sensor?' · '+s.sensor:'')+
    ' · heap '+Math.round(s.heap/1024)+' kB'+fsPct;
  $('wifiTxt').textContent='WiFi '+s.rssi+' dBm';
  setDot($('wifiDot'),s.rssi>-75?C('--good'):C('--warn'));
  var m=s.mqtt;
  if(!m.enabled){$('mqttTxt').textContent='MQTT off';setDot($('mqttDot'),C('--muted'))}
  else if(m.connected){$('mqttTxt').textContent='MQTT connected';setDot($('mqttDot'),C('--good'))}
  else{$('mqttTxt').textContent='MQTT connecting…';setDot($('mqttDot'),C('--warn'))}
  if(o){
    $('outTxt').textContent='Outside'+(o.place?' · '+o.place:'')+' · '+Math.round(o.age_s/60)+' min ago';
    setDot($('outDot'),C('--good'));
  }else if(CFG&&CFG.lat!=null){$('outTxt').textContent='Outside · no data yet';setDot($('outDot'),C('--warn'))}
  else{$('outTxt').textContent='Outdoor off';setDot($('outDot'),C('--muted'))}
  $('upTxt').textContent='Uptime '+fmtUp(s.uptime);
  verdict(s);
}
function pollStatus(){
  getJSON('/api/status').then(function(s){
    LAST=s;renderStatus(s);
  }).catch(function(){
    $('tsub').textContent=$('hsub').textContent=$('dsub').textContent='device unreachable';
  });
}
function pollHistory(){
  getJSON('/api/history').then(function(h){
    HIST=h;if(RANGE===3)drawAll();
  }).catch(function(){});
}
// Only the selected range is fetched; later refreshes append just the new rows.
function fetchLog(force){
  var from=RANGE?Math.floor(Date.now()/1000-RANGE*3600):0,req=++LOGREQ;
  if(LOG&&from>=LOGFROM){
    if(!force&&Date.now()-LOGAT<240000){drawAll();return}
    var last=LOG.length?LOG[LOG.length-1][0]:LOGFROM;
    getJSON('/api/log?since='+(last+1)).then(function(d){
      if(req!==LOGREQ)return;
      LOG=LOG.concat(d);LOGAT=Date.now();drawAll();
    }).catch(function(){});
    return;
  }
  drawAll();
  getJSON('/api/log'+(from?'?since='+from:'')).then(function(d){
    if(req!==LOGREQ)return;
    LOG=d;LOGFROM=from;LOGAT=Date.now();drawAll();
  }).catch(function(){});
}

$('ranges').addEventListener('click',function(e){
  var b=e.target.closest('button');if(!b)return;
  RANGE=+b.dataset.r;
  var bs=$('ranges').querySelectorAll('button');
  for(var i=0;i<bs.length;i++)bs[i].classList.toggle('on',bs[i]===b);
  fetchLog(false);
});

// ---- events ----
function loadEvents(){
  // one request: user events plus the device's sunrise/sunset for the logged span
  getJSON('/api/events').then(function(d){
    EVENTS=d.filter(function(e){return !e.kind||e.kind==='user'});
    SUN=d.filter(function(e){return e.kind==='sunrise'||e.kind==='sunset'});
    renderEvents();drawAll();
  }).catch(function(){});
}
var SHOWSUN=false;
function renderEvents(){
  var list=$('evList');list.textContent='';
  $('evCount').textContent=EVENTS.length?EVENTS.length+(EVENTS.length===1?' event':' events'):'';
  $('sunSwL').style.display=SUN.length?'':'none';
  var all=SHOWSUN?EVENTS.concat(SUN).sort(function(a,b){return a.ts-b.ts}):EVENTS;
  if(!all.length){
    var n=document.createElement('div');n.className='note';
    n.textContent='No events yet. Use + Event, or right-click a chart (long-press on a phone) to mark a moment, e.g. "dehumidifier on, set to 50%".';
    list.appendChild(n);return;
  }
  for(var i=all.length-1;i>=0;i--)(function(e){
    var row=document.createElement('div');row.className='evrow';
    var w=document.createElement('span');w.className='when';w.textContent=fmtFull(e.ts);
    var t=document.createElement('span');t.className='what';t.textContent=e.text;
    if(e.kind==='sunrise'||e.kind==='sunset'){  // computed, not editable
      row.className='evrow sun';t.textContent=(e.kind==='sunrise'?'☀ ':'☾ ')+e.text;
      row.appendChild(w);row.appendChild(t);list.appendChild(row);return;
    }
    var ed=document.createElement('button');ed.className='lnk';ed.type='button';ed.textContent='edit';
    ed.onclick=function(){openEvent(e)};
    var del=document.createElement('button');del.className='lnk';del.type='button';del.textContent='delete';
    del.onclick=function(){deleteEvent(e)};
    row.appendChild(w);row.appendChild(t);row.appendChild(ed);row.appendChild(del);
    list.appendChild(row);
  })(all[i]);
}
try{SHOWSUN=localStorage.getItem('showSun')==='1'}catch(e){}
$('sunSw').checked=SHOWSUN;
$('sunSw').addEventListener('change',function(){
  SHOWSUN=this.checked;try{localStorage.setItem('showSun',SHOWSUN?'1':'0')}catch(e){}
  renderEvents();
});
function toLocalInput(ts){
  var d=new Date(ts*1000);
  return d.getFullYear()+'-'+pad2(d.getMonth()+1)+'-'+pad2(d.getDate())+'T'+pad2(d.getHours())+':'+pad2(d.getMinutes());
}
function fromLocalInput(s){
  var m=/^(\d{4})-(\d\d)-(\d\d)T(\d\d):(\d\d)/.exec(s);
  return m?new Date(+m[1],m[2]-1,+m[3],+m[4],+m[5]).getTime()/1000:NaN;
}
var EVED=null,EVTS0=0,EVTSSTR='';
function openEvent(ev,ts){
  EVED=ev||null;
  EVTS0=ev?ev.ts:Math.round(ts||Date.now()/1000);
  $('evTs').value=EVTSSTR=toLocalInput(EVTS0);
  $('evText').value=ev?ev.text:'';
  $('evTitle').textContent=ev?'Edit event':'Add event';
  $('evDel').style.display=ev?'':'none';
  $('evMsg').textContent='';
  $('evOverlay').classList.add('open');
  setTimeout(function(){$('evText').focus()},50);
}
function closeEvent(){$('evOverlay').classList.remove('open')}
function saveEv(e){
  e.preventDefault();
  var text=$('evText').value.trim(),v=$('evTs').value;
  var ts=v===EVTSSTR?EVTS0:fromLocalInput(v);
  if(!text){$('evMsg').textContent='describe what happened';return false}
  if(new TextEncoder().encode(text).length>100){$('evMsg').textContent='too long (100 bytes max)';return false}
  if(isNaN(ts)){$('evMsg').textContent='pick a time';return false}
  $('evMsg').textContent='saving…';
  var p=EVED?sendJSON('PUT','/api/events/'+EVED.id,{text:text,ts:Math.round(ts)})
            :sendJSON('POST','/api/events',{text:text,ts:Math.round(ts)});
  p.then(function(res){
    if(!res.httpOk){$('evMsg').textContent=res.error||('failed ('+res.status+')');return}
    closeEvent();loadEvents();
  }).catch(function(){$('evMsg').textContent='save failed'});
  return false;
}
function deleteEvent(ev){
  if(!confirm('Delete event "'+ev.text+'"?'))return;
  sendJSON('DELETE','/api/events/'+ev.id).then(function(res){
    if(!res.httpOk){alert(res.error||'delete failed');return}
    closeEvent();loadEvents();
  });
}
$('addEv').addEventListener('click',function(){openEvent(null)});
$('evDel').addEventListener('click',function(){if(EVED)deleteEvent(EVED)});
$('evClose').addEventListener('click',closeEvent);
$('evOverlay').addEventListener('click',function(e){if(e.target===$('evOverlay'))closeEvent()});

// ---- settings modal ----
function openModal(){$('overlay').classList.add('open');loadCfg()}
function closeModal(){$('overlay').classList.remove('open')}
$('gearBtn').addEventListener('click',openModal);
$('closeBtn').addEventListener('click',closeModal);
$('overlay').addEventListener('click',function(e){if(e.target===$('overlay'))closeModal()});
document.addEventListener('keydown',function(e){if(e.key==='Escape'){closeModal();closeEvent()}});

$('unitSeg').addEventListener('click',function(e){
  var b=e.target.closest('button');if(!b)return;
  UNIT=b.dataset.u;
  try{localStorage.setItem('unit',UNIT)}catch(x){}
  var bs=$('unitSeg').querySelectorAll('button');
  for(var i=0;i<bs.length;i++)bs[i].classList.toggle('on',bs[i]===b);
  renderStatus(LAST);drawAll();
});

function loadCfg(){
  getJSON('/api/config').then(function(c){
    CFG=c;
    $('dname').value=c.name||'';
    $('men').checked=c.enabled;$('mhost').value=c.host;$('mport').value=c.port;
    $('muser').value=c.user;$('mtopic').value=c.topic;$('mint').value=c.interval;
    $('mpass').placeholder=c.hasPass?'(unchanged)':'';
    $('lat').value=c.lat!=null?c.lat:'';$('lon').value=c.lon!=null?c.lon:'';
    $('place').value=c.place||'';
  });
}
function saveCfg(e){
  e.preventDefault();
  var la=$('lat').value.trim(),lo=$('lon').value.trim();
  if((la==='')!==(lo==='')){$('saveMsg').textContent='enter both latitude and longitude, or neither';return false}
  var body={name:$('dname').value.trim(),
    enabled:$('men').checked,host:$('mhost').value.trim(),
    port:+$('mport').value||1883,user:$('muser').value.trim(),
    pass:$('mpass').value,topic:$('mtopic').value.trim()||'mycasita',
    interval:+$('mint').value||60,
    lat:la===''?null:+la,lon:lo===''?null:+lo,place:$('place').value.trim()};
  $('saveMsg').textContent='saving…';
  sendJSON('POST','/api/config',body)
    .then(function(res){
      if(!res.httpOk){$('saveMsg').textContent=res.error||'save failed';return}
      $('mpass').value='';
      if(res.reboot){
        $('saveMsg').textContent='saved — device restarting…';
        setTimeout(function(){location.reload()},9000);
      }else{
        $('saveMsg').textContent='saved ✓';
        setTimeout(function(){$('saveMsg').textContent=''},4000);loadCfg();
        setTimeout(pollStatus,6000);
      }
    })
    .catch(function(){$('saveMsg').textContent='save failed'});
  return false;
}

// City search runs in the browser against Open-Meteo's geocoding API (CORS).
// navigator.geolocation needs a secure context, which http://*.local isn't.
function searchLoc(){
  var q=$('locQ').value.trim(),box=$('locRes');
  box.textContent='';if(!q)return;
  $('locMsg').textContent='searching…';
  fetch('https://geocoding-api.open-meteo.com/v1/search?count=5&language=en&format=json&name='+encodeURIComponent(q))
    .then(function(r){return r.json()}).then(function(d){
      var rs=d.results||[];
      $('locMsg').textContent=rs.length?'':'no matches';
      rs.forEach(function(r){
        var b=document.createElement('button');b.type='button';
        var label=r.name+(r.admin1?', '+r.admin1:'');
        b.textContent=label+(r.country?', '+r.country:'')+' ';
        var sm=document.createElement('small');
        sm.textContent='('+r.latitude.toFixed(3)+', '+r.longitude.toFixed(3)+')';
        b.appendChild(sm);
        b.onclick=function(){
          $('lat').value=+r.latitude.toFixed(4);$('lon').value=+r.longitude.toFixed(4);
          $('place').value=label.slice(0,48);box.textContent='';
          $('locMsg').textContent='selected — press Save';
        };
        box.appendChild(b);
      });
    }).catch(function(){$('locMsg').textContent='search failed (is this browser online?)'});
}
$('locGo').addEventListener('click',searchLoc);
$('locQ').addEventListener('keydown',function(e){if(e.key==='Enter'){e.preventDefault();searchLoc()}});

// CSV: one row per logged sample (°C); each event (user, sunrise, sunset) is
// attached to the first sample at or after its time, in "event"/"event_kind".
function csvCell(v){return v==null?'':String(v)}
function csvText(s){return /[",\n\r]/.test(s)?'"'+s.replace(/"/g,'""')+'"':s}
$('csv').addEventListener('click',function(e){
  e.preventDefault();
  Promise.all([getJSON('/api/log'),getJSON('/api/events')]).then(function(r){
    var d=r[0],ev=r[1],j=0,lines=['timestamp,temperature_c,humidity_pct,dew_point_c,'+
      'outdoor_temperature_c,outdoor_humidity_pct,outdoor_dew_point_c,event,event_kind'];
    for(var i=0;i<d.length;i++){
      var notes=[],kinds=[];
      while(j<ev.length&&(ev[j].ts<=d[i][0]||i===d.length-1)){notes.push(ev[j].text);kinds.push(ev[j].kind||'user');j++}
      var row=[new Date(d[i][0]*1000).toISOString()];
      for(var k=1;k<7;k++)row.push(csvCell(d[i][k]));
      row.push(csvText(notes.join(' | ')),kinds.join(' | '));
      lines.push(row.join(','));
    }
    var a=document.createElement('a');
    a.href=URL.createObjectURL(new Blob([lines.join('\n')+'\n'],{type:'text/csv'}));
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

renderEvents();
getJSON('/api/config').then(function(c){CFG=c;renderStatus(LAST)}).catch(function(){});
pollStatus();pollHistory();fetchLog(false);loadEvents();
setInterval(pollStatus,5000);
setInterval(pollHistory,60000);
setInterval(function(){fetchLog(true);loadEvents()},300000);
setInterval(drawAll,30000);
</script>
</body>
</html>
)HTML";
