/* =====================================================================
   web_gw.h - the gateway web page
   ---------------------------------------------------------------------
   PUT THIS FILE IN THE SAME FOLDER AS THE .ino SKETCH (next to fonts.h and proto.h).

   The whole dashboard (HTML + CSS + JavaScript) is one string, PAGE, so it
   can be edited without touching the firmware. The sketch serves it from
   flash with   server.send_P(200, "text/html", PAGE);   and nothing is
   substituted into it: what you see here is exactly what the phone gets.

   Rules when editing:
     * The page is a C++ raw string whose delimiter is the word HTML. Keep
       it as one string, and never type the closing delimiter (a right
       bracket, then HTML, then a double quote) inside the page itself.
     * Everything must stay inline. The access point has no internet, so no
       CDN links, web fonts or external images.
     * The page talks to the firmware only through these URLs:
         /          the page            /devs         cabinets and state (JSON)
         /set?id=.. change a setting    /fonts        font names and sizes
         /discover  /push?id=  /forget?id=  /save   cabinet management
         /wifi /scan /forgetnet /mode   router and Online/Offline
       The names and JSON fields it uses (szpx, yoff, ydy, ...) are defined
       in Radio/cabinets.h (cabJson, cabApply); change both together.
     * After a change, re-flash the gateway board only.
   ===================================================================== */
#pragma once

static const char PAGE[] PROGMEM = R"HTML(<!doctype html><html><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>P10 Gateway</title><style>
*{box-sizing:border-box}
body{margin:0 auto;max-width:560px;padding:16px;background:#0d1117;color:#e6edf3;
font:16px/1.45 -apple-system,system-ui,"Segoe UI",Roboto,sans-serif}
h1{font-size:19px;margin:0 0 3px;display:flex;align-items:center;gap:9px}
.dot{width:9px;height:9px;border-radius:50%;background:#3fb950;flex:none}
.dot.off{background:#f85149}
.sub{color:#8b949e;font-size:13px;margin:0 0 18px}
.card{background:#161b22;border:1px solid #30363d;border-radius:12px;padding:14px;margin-bottom:12px}
label{display:block;font-size:12px;color:#8b949e;margin-bottom:8px;letter-spacing:.06em;text-transform:uppercase}
input[type=text]{width:100%;padding:13px;font-size:19px;border-radius:9px;border:1px solid #30363d;background:#0d1117;color:#fff}
.sendbtn{width:100%;margin-top:8px;padding:13px;font-size:16px;border:0;border-radius:9px;background:#21262d;color:#8b949e;cursor:pointer}
.sendbtn.dirty{background:#238636;color:#fff}
input[type=text]:focus{outline:0;border-color:#1f6feb}
.seg{display:flex;gap:6px;flex-wrap:wrap}
.seg button{flex:1;min-width:52px;padding:11px 4px;font-size:14px;border:1px solid #30363d;
background:#0d1117;color:#8b949e;border-radius:9px;cursor:pointer}
.seg button.on{background:#1f6feb;border-color:#1f6feb;color:#fff}
input[type=range]{width:100%;accent-color:#1f6feb}
.rv{display:flex;justify-content:space-between;font-size:12px;color:#8b949e;margin-top:4px}
.btns{display:flex;gap:8px}
.btns button{flex:1;padding:12px;font-size:15px;border:0;border-radius:9px;background:#21262d;color:#e6edf3;cursor:pointer}
.btns button.pri{background:#238636;color:#fff}
.btns button.alt{background:#1f6feb;color:#fff}
.btns button.bad{background:#6e2a2a;color:#fff}
.half{display:flex;gap:12px}.half>div{flex:1}
.step{display:flex;align-items:center;gap:8px}
.ss{display:flex;align-items:center;gap:8px;margin-top:10px}
.ss input{flex:1;margin:0}
.ss button{width:46px;padding:10px 0;font-size:21px;border:1px solid #30363d;background:#0d1117;color:#e6edf3;border-radius:9px;cursor:pointer;touch-action:manipulation}
.step button{width:42px;padding:10px 0;font-size:19px;border:1px solid #30363d;background:#0d1117;color:#e6edf3;border-radius:9px;cursor:pointer}
.step span{flex:1;text-align:center;font-size:22px;font-weight:600}
table.grid{border-collapse:separate;border-spacing:4px;margin:10px auto 2px}
table.grid td{width:42px;height:28px;text-align:center;font-size:13px;background:#0d1117;
border:1px solid #30363d;border-radius:6px;color:#58a6ff;cursor:pointer;user-select:none}
table.grid td.sel{background:#1f6feb;border-color:#1f6feb;color:#fff}
select{width:100%;padding:12px;font-size:16px;border-radius:9px;border:1px solid #30363d;background:#0d1117;color:#e6edf3}
.hint{font-size:12px;color:#8b949e;text-align:center;margin:6px 0 0}
.warn{color:#d29922}
.sw{display:flex;justify-content:space-between;align-items:center;padding:8px 0;font-size:14px;color:#c9d1d9}
.sw button{width:60px;padding:6px 0;font-size:12px;border:1px solid #30363d;background:#0d1117;color:#8b949e;border-radius:7px;cursor:pointer}
.sw button.on{background:#1f6feb;border-color:#1f6feb;color:#fff}
.dev{display:flex;align-items:center;gap:10px;width:100%;padding:11px 12px;margin-bottom:6px;
border:1px solid #30363d;background:#0d1117;border-radius:10px;cursor:pointer;color:#c9d1d9;text-align:left}
.dev.on{border-color:#1f6feb;background:#132032}
.dev .nm{font-size:16px;font-weight:600;color:#e6edf3;flex:1}
.dev .mt{font-size:11px;color:#8b949e;font-family:ui-monospace,monospace}
pre{font:12px/1.5 ui-monospace,Menlo,monospace;color:#8b949e;margin:0;white-space:pre-wrap}
.adv{color:#8b949e;font-size:13px;cursor:pointer;user-select:none}
#panel{display:none}
#ctl.off{opacity:.35;pointer-events:none}
.strip{display:flex;flex-wrap:wrap;gap:6px;margin:0 0 14px}
.chip{font-size:12px;padding:4px 9px;border-radius:99px;border:1px solid #30363d;background:#161b22;color:#8b949e}
.chip.ok{color:#3fb950;border-color:#23602f}.chip.bad{color:#f85149;border-color:#6e2a2a}
.banner{background:#3a2a0b;border:1px solid #6d4e0f;color:#e3b341;border-radius:10px;padding:10px 12px;margin-bottom:12px;font-size:14px}
.ro{width:100%;padding:13px;font-size:19px;border-radius:9px;border:1px solid #30363d;background:#0d1117;color:#e6edf3}
.ro.small{font-size:15px;color:#8b949e}
</style></head><body>
<h1><span class="dot" id="dot"></span>P10 Gateway</h1>
<p class="sub" id="sub">searching&hellip;</p>
<div class="strip" id="strip"></div>
<div class="banner" id="warn" style="display:none"></div>
<div class="card"><label>Mode</label>
<div class="seg" id="mode"><button data-v="1">Online</button><button data-v="2">Offline</button></div>
<p class="hint" id="modeh">&nbsp;</p></div>

<div class="card">
<label>Wi-Fi for Online mode</label>
<p class="hint" id="nst" style="text-align:left;margin:0 0 10px">&nbsp;</p>
<div id="saved"></div>
<div class="btns" style="margin-bottom:10px"><button type="button" id="scan" class="alt">Show available Wi-Fi</button></div>
<div id="found"></div>
<label for="ssid">Wi-Fi name</label><input type="text" id="ssid" maxlength="32" autocomplete="off" autocapitalize="off">
<label for="wpw" style="margin-top:10px">Wi-Fi password</label><input type="text" id="wpw" maxlength="64" autocomplete="off" autocapitalize="off">
<button type="button" id="nsave" class="sendbtn">Save</button>
<button type="button" id="golive" class="sendbtn dirty">Save and go Online</button>
</div>

<div class="card">
<label>Cabinets</label><div id="devs"></div>
<div class="btns" style="margin-top:8px">
<button id="disc" class="alt">Search again</button>
<button id="forget" class="bad">Forget</button></div>
</div>

<div id="ctl" class="off">
<div class="card">
<label>Cabinet</label>
<div class="ro" id="nm">&nbsp;</div>
<p class="hint" id="idh" style="text-align:left">&nbsp;</p>
<label style="margin-top:14px">Join channels</label>
<div class="seg" id="lk"><button data-v="0">Separate</button><button data-v="1">Side by side</button>
<button data-v="2">Stacked</button><button data-v="3">Mirror</button></div>
<div class="seg" id="lg" style="display:none;margin-top:6px"><button data-v="0">A + B + C</button>
<button data-v="1">A + B</button><button data-v="2">B + C</button><button data-v="3">A + C</button></div>
<p class="hint" id="lkh">&nbsp;</p>
<label style="margin-top:14px">Channel</label>
<div class="seg" id="cs"><button data-v="0">A</button><button data-v="1">B</button><button data-v="2" id="chC" style="display:none">C</button></div>
</div>

<div class="card">
<label>Shows</label><div class="ro small" id="shows">&nbsp;</div>
<p class="hint">Set in this cabinet's own code (cabinet.h). To change it, edit that file and re-flash the cabinet.</p>
</div>

<div class="card">
<label for="txt" id="msglbl">Message</label>
<input type="text" id="txt" maxlength="150" placeholder="type here" autocomplete="off">
<button type="button" id="snd" class="sendbtn">Send</button>
<button type="button" id="live" class="sendbtn" style="display:none">Resume live score</button>
<p class="hint" id="tsth" style="display:none">Test text is showing. The live score is held back until you resume it or the score changes.</p>
<div class="rv"><span id="winfo">&nbsp;</span><span id="fit">&nbsp;</span></div>
</div>

<div class="card">
<label id="pl">Panel layout</label>
<div class="half">
<div><div class="rv" style="margin:0 0 6px"><span>ACROSS</span></div>
<div class="step"><button data-a="px-">&minus;</button><span id="pxv">1</span><button data-a="px+">+</button></div></div>
<div><div class="rv" style="margin:0 0 6px"><span>DOWN</span></div>
<div class="step"><button data-a="py-">&minus;</button><span id="pyv">1</span><button data-a="py+">+</button></div></div>
</div>
<div id="gridprev"></div><p class="hint" id="ordh">&nbsp;</p>
<div class="sw"><span>Cable snakes back each row</span><button id="sw_serp">off</button></div>
<div class="sw"><span>Chain starts at the right</span><button id="sw_right">off</button></div>
<div class="sw"><span>Chain starts on the bottom row</span><button id="sw_below">off</button></div>
<div class="sw"><span>Reverse whole order</span><button id="sw_rev">off</button></div>
<div class="btns" style="margin-top:10px"><button id="ordrst" class="alt">Reset order</button></div>
<label style="margin-top:14px">Test pattern (whole cabinet)</label>
<div class="seg" id="tp"><button data-v="0">Off</button><button data-v="1">Identify</button>
<button data-v="2">All LEDs</button><button data-v="3">Panel edges</button></div>
<p class="hint" id="tph">&nbsp;</p>
</div>

<div class="card">
<label for="fnt">Font</label>
<select id="fnt"></select>
<div class="seg" id="bld" style="margin-top:8px"><button data-v="0">Normal</button><button data-v="1" style="font-weight:800">Bold</button></div>
<p class="hint" id="fnth">&nbsp;</p>
</div>

<div class="card">
<label>Text height</label><div class="seg" id="sz">
<button data-v="0">Fit</button><button data-v="8">8</button><button data-v="11">11</button>
<button data-v="16">16</button><button data-v="24">24</button><button data-v="30">30</button></div>
<div class="ss"><button id="szm" aria-label="smaller">&minus;</button>
<input type="range" id="szr" min="3" max="64" step="1">
<button id="szp" aria-label="bigger">+</button></div>
<p class="hint" id="szh">&nbsp;</p>
</div>

<div class="card">
<label>Text position</label>
<div class="seg">
<button id="yup">&#9650; Up</button><button id="ydn">&#9660; Down</button><button id="yct">Centre</button></div>
<p class="hint" id="yh">&nbsp;</p>
</div>

<div class="card"><label>Mode</label><div class="seg" id="md">
<button data-v="0">Auto</button><button data-v="1">Static</button><button data-v="2">Scroll</button></div></div>

<div class="card"><label for="spd">Scroll speed</label>
<input type="range" id="spd" min="10" max="490" step="5">
<div class="rv"><span>slower</span><span id="spdv"></span><span>faster</span></div></div>

<div class="card"><label for="br" id="brl">Brightness</label>
<input type="range" id="br" min="1" max="100">
<div class="rv"><span>1%</span><span id="brv"></span><span>100%</span></div></div>

<div class="card"><div class="adv" id="advt">&#9656; Advanced</div><div id="panel">
<label for="spi" style="margin-top:14px">Panel clock</label>
<input type="range" id="spi" min="1" max="20">
<div class="rv"><span>1 MHz</span><span id="spiv"></span><span>20 MHz</span></div>
<div class="sw" id="flipbox" style="margin-top:14px"><span>Swap outputs A and B (ribbons plugged in the wrong sockets)</span><button id="sw_flip">off</button></div>
<div id="mapbox" style="display:none;margin-top:14px"><label for="omap">Which socket each channel uses</label>
<select id="omap"></select></div>
<pre id="st" style="margin-top:12px"></pre></div></div>
</div>

<div class="card btns">
<button id="resend">Resend</button><button id="sav" class="pri">Save all</button>
</div>

<script>
var D=[],sel=null,CH=0,tmr={},NET=null,RADIO={};
// Link mode, output map and tests are described in proto.h; keep these the same.
var LG=[[0,1,2],[0,1],[1,2],[0,2]];
var MAPS=[[0,1,2],[1,0,2],[0,2,1],[2,1,0],[1,2,0],[2,0,1]];
var TH=['Normal picture','Each panel shows its own number','Every LED on: look for dead ones. Draws the most power, about 4 A a panel',
 'A frame round every panel: look for one that is missing or in the wrong place'];
q('omap').innerHTML=MAPS.map(function(m,i){return '<option value="'+i+'">'+m.map(function(s,c){
 return 'ABC'.charAt(c)+' = socket '+(s+1)}).join(',  ')+'</option>'}).join('');
// ALL CABINETS offers only what every cabinet has.
function nch(d){return sel==='*'?2:d.c.length}
// The channels that make one display with channel c.
function group(d,c){var g=d.link&3?LG[d.link>>2].filter(function(x){return x<d.c.length}):[c];
 return g.indexOf(c)<0?[c]:g}
function linkHint(d){var k=d.link&3;
 if(!k)return 'Every channel is a separate display';
 var g=LG[d.link>>2].filter(function(x){return x<d.c.length}),n=g.map(function(c){return 'ABC'.charAt(c)});
 var rest=d.c.length>g.length?'. The other channel is on its own':'';
 return (k===1?'One display, left to right: '+n.join(', '):k===2?'One display, top to bottom: '+n.join(', '):
  n.slice(1).join(' and ')+' repeat'+(n.length>2?'':'s')+' exactly what '+n[0]+' shows')+rest}
var FONTS=[];   // by font number; removed fonts leave a gap
function q(i){return document.getElementById(i)}
// Names come from each cabinet's own code, so they are only ever shown as text.
function esc(s){return String(s).replace(/[&<>"']/g,function(c){return '&#'+c.charCodeAt(0)+';'})}
function cur(){ if(sel==='*') return D.length?D[0]:null;
 for(var i=0;i<D.length;i++) if(D[i].id===sel) return D[i]; return null }
function send(p){if(sel===null)return;fetch('/set?id='+encodeURIComponent(sel)+'&ch='+CH+'&'+p)
 .then(function(r){return r.json()}).then(draw)
 .catch(function(){q('dot').className='dot off'})}
function lazy(k,f,ms){clearTimeout(tmr[k]);tmr[k]=setTimeout(function(){send(f())},ms)}
function seg(id,v){var b=q(id).getElementsByTagName('button');
 for(var i=0;i<b.length;i++)b[i].className=(b[i].getAttribute('data-v')==''+v)?'on':''}
function surfH0(d){var h=group(d,CH).map(function(c){return 16*d.c[c].py}),k=d.link&3;
 return k===2?h.reduce(function(a,b){return a+b}):k===1?Math.max.apply(null,h):h[0]}
function surfH(d,ss){var h=surfH0(d);return ss.szpx?ss.szpx:(h>2?h-2:h)}
// Text height in pixels. Fit = fill the display leaving one dark row top and bottom.
// SZ.until holds the value just tapped for a moment, so a reply to an earlier
// tap cannot snap the slider back while the next one is on its way.
var SZ={v:0,chh:32,until:0,cur:0};
function sizeui(px,mp,chh){SZ.chh=chh;SZ.cur=px?px:mp;
 if(Date.now()<SZ.until)return;
 var r=q('szr');r.max=Math.max(chh,8);r.value=SZ.cur;seg('sz',px);
 q('szh').textContent=px?px+' px tall':'Fit: '+mp+' px tall, one blank row above and below'}
function szset(v){SZ.v=v;SZ.until=Date.now()+700;q('szr').value=v;seg('sz',v);
 q('szh').textContent=v+' px tall';
 lazy('szpx',function(){return 'szpx='+v},120)}
function szstep(d){var b=Date.now()<SZ.until?SZ.v:SZ.cur;
 szset(Math.max(3,Math.min(Math.max(SZ.chh,8),b+d)))}
q('szr').oninput=function(){szset(+this.value)};
// Press and hold repeats, so ten rows is one long press, not ten taps.
function holdbtn(id,fn){var el=q(id),t=0,iv=0;
 function stop(){clearTimeout(t);clearInterval(iv)}
 el.onpointerdown=function(e){e.preventDefault();fn();
  t=setTimeout(function(){iv=setInterval(fn,110)},450)};
 el.onpointerup=stop;el.onpointerleave=stop;el.onpointercancel=stop}
holdbtn('szm',function(){szstep(-1)});holdbtn('szp',function(){szstep(1)});
// Text position: whole LED rows, relative so quick taps are never lost.
function yui(y){q('yh').textContent=y===0?'centred':
 Math.abs(y)+(Math.abs(y)===1?' row ':' rows ')+(y>0?'down':'up')+' from centre'}
holdbtn('yup',function(){send('ydy=-1')});holdbtn('ydn',function(){send('ydy=1')});
q('yct').onclick=function(){send('yoff=0')};
function sw(id,v){var b=q(id);b.className=v?'on':'';b.textContent=v?'on':'off'}
// The order comes from the firmware, not from a second copy of the
// cable-path formula here, so the preview cannot disagree with the panels.
var SEL=0;
function gridHTML(cc,L){var px=cc.px,py=cc.py,o=cc.ord||[],h='<table class="grid">';
 for(var gy=0;gy<py;gy++){h+='<tr>';for(var gx=0;gx<px;gx++){
  var m=(o[gy*px+gx]|0)+1;
  h+='<td data-m="'+m+'"'+(SEL===m?' class="sel"':'')+'>'+L+m+'</td>'}h+='</tr>'}
 return h+'</table>'}
function ordHint(cc){
 if(SEL)return 'now tap where panel '+SEL+' should go';
 return (cc.custom?'custom order':'cable path order')+
        ' - tap two panels to swap them';}
function devList(){var h='';
 h+='<button class="dev'+(sel==='*'?' on':'')+'" data-id="*">'+
    '<span class="dot"></span><span class="nm">ALL CABINETS</span>'+
    '<span class="mt">'+D.length+'</span></button>';
 for(var k=0;k<D.length;k++){var d=D[k];
  h+='<button class="dev'+(sel===d.id?' on':'')+'" data-id="'+esc(d.id)+'">'+
     '<span class="dot'+(d.on?'':' off')+'"></span>'+
     '<span class="nm">'+esc(d.name)+'</span><span class="mt">'+esc(d.id)+d.c.map(function(c,i){
      return '  '+'ABC'.charAt(i)+' '+c.px+'x'+c.py}).join('')+(d.dup?'  DUPLICATE':'')+'</span></button>'}
 if(!D.length) h+='<p class="hint">no cabinets yet &mdash; power them on, they appear by themselves</p>';
 return h}
// Same order as hardwareFields() in src/live/hardware.js
var FIELDS=['Typed message','Total','Wickets','Extras','Batsman 1 name','Batsman 1 runs',
 'Batsman 2 name','Batsman 2 runs','Innings overs','Day overs','Bowler name','Bowler overs',
 'Bowler runs','Bowler wickets','Team 1 name','Team 2 name','Team 1, 1st innings',
 'Team 1, 2nd innings','Team 2, 1st innings','Team 2, 2nd innings'];
var savedKey='';
// Network names come from other people's routers, so they are only ever
// set as text, never as HTML.
function row(name,note,action){
 var b=document.createElement('button');b.type='button';b.className='dev';
 var a=document.createElement('span');a.className='nm';a.textContent=name;
 var m=document.createElement('span');m.className='mt';m.textContent=note;
 b.appendChild(a);b.appendChild(m);b.onclick=action;return b}
function post(url,data){return fetch(url,{method:'POST',body:new URLSearchParams(data)}).then(function(r){
 if(!r.ok)return r.text().then(function(t){q('nst').textContent=t;throw t});return r})}
function netui(n){
 q('nst').textContent=n.err?'Last try: '+n.err:!n.saved.length?'Choose your Wi-Fi below':'Ready to go online';
 var key=JSON.stringify(n.saved);
 if(key!==savedKey){savedKey=key;var box=q('saved');box.textContent='';
  n.saved.forEach(function(s){box.appendChild(row(s,'saved, tap to remove',function(){
   post('/forgetnet',{ssid:s}).then(function(r){return r.json()}).then(draw)}))})}}
function scanPoll(start){
 fetch('/scan'+(start?'?start=1':'')).then(function(r){return r.json()}).then(function(j){
  if(j.busy){setTimeout(function(){scanPoll(false)},1200);return}
  var box=q('found');box.textContent='';q('scan').textContent='Search again';
  if(!j.nets.length)box.textContent='Nothing found. The ESP32 sees 2.4 GHz networks only.';
  j.nets.forEach(function(w){box.appendChild(row(w.ssid,w.rssi>-60?'strong':w.rssi>-75?'fair':'weak',function(){
   q('ssid').value=w.ssid;q('wpw').value='';box.textContent='';q('wpw').focus()}))})})
  .catch(function(){setTimeout(function(){scanPoll(false)},2000)})}
function chip(t,c){return '<span class="chip'+(c?' '+c:'')+'">'+esc(t)+'</span>'}
function stripui(j){var n=j.net||{},m=j.match||{},radio=j.radio||{},h='';
 h+=chip(n.mode===2?'Offline':'Online',n.mode===2?'':'ok');
 h+=chip(n.mode===2?'router off':n.online?'router '+n.ip:'router: not joined',n.mode===2?'':n.online?'ok':'bad');
 if(n.mode!==2){h+=chip(m.mqtt?'live score connected':'live score: not connected',m.mqtt?'ok':'bad');
  h+=chip(m.code?'match '+m.code:'match: not found',m.code?'ok':'bad');
  if(m.age>=0)h+=chip('score '+m.age+'s ago','')}
 h+=chip(radio.ok?'radio board OK, '+radio.online+'/'+radio.cabs+' cabinets online':'RADIO BOARD NOT ANSWERING',radio.ok?'ok':'bad');
 q('strip').innerHTML=h;
 var w=[];
 if(!radio.ok)w.push('The radio board is not answering. Check the three wires between the boards (TX to RX crossed, and GND) and that it has power.');
 if(radio.full)w.push('All 19 cabinet slots are used by other IDs. A new cabinet is being ignored. Forget one that is gone for good.');
 for(var i=0;i<D.length;i++)if(D[i].dup)w.push('Two boards announce the ID '+D[i].id+'. Give one of them its own CAB_PRESET and re-flash it.');
 var old=D.filter(function(d){return d.old}).map(function(d){return d.name});
 if(old.length)w.push('These cabinets have older software without the chosen font or bold. Flash RX_panel on them again: '+old.join(', ')+'.');
 q('warn').style.display=w.length?'block':'none';q('warn').textContent=w.join('  ');
 seg('mode',n.mode||1);
 q('modeh').textContent=n.mode===2?'Own network only. No router, no internet. Panels keep working.':
  'Joins your router and listens for the live score. This network stays up too.'}
q('mode').onclick=function(e){if(e.target.tagName!=='BUTTON')return;
 post('/mode',{mode:e.target.getAttribute('data-v')}).then(function(r){return r.json()}).then(draw).catch(function(){})};
q('scan').onclick=function(){q('scan').textContent='Searching...';scanPoll(true)};
function saveNet(){
 return post('/wifi',{ssid:q('ssid').value,pass:q('wpw').value})
 .then(function(r){q('ssid').value='';q('wpw').value='';return r.json()}).then(draw)}
q('nsave').onclick=function(){saveNet().catch(function(){})};
q('golive').onclick=function(){
 saveNet().then(function(){return post('/mode',{mode:'1'})}).then(function(r){return r.json()}).then(draw)
 .catch(function(){})};
function draw(j){
 if(j.net){NET=j.net;netui(j.net)}
 if(j.radio)RADIO=j.radio;
 D=j.devs||D;q('dot').className='dot';
 var on=0;for(var k=0;k<D.length;k++) if(D[k].on) on++;
 q('sub').textContent=D.length+' cabinet(s), '+on+' online  |  up '+j.up+'s';
 stripui({net:NET,match:j.match||{},radio:RADIO});
 q('devs').innerHTML=devList();
 var d=cur();
 q('ctl').className=(sel===null||!d)?'off':'';
 if(!d)return;
 var n3=nch(d)>2;if(CH>=nch(d))CH=0;
 var cc=d.c[CH], gr=group(d,CH), si=gr[0], ss=d.s[si], L='ABC'.charAt(CH);
 var fi=(d.f||[0,0])[si]|0;
 q('shows').textContent=sel==='*'?'each cabinet shows its own field':FIELDS[fi]||'Typed message';
 var tst=(d.tst||[0,0])[si]|0;
 q('live').style.display=tst?'':'none';q('tsth').style.display=tst?'':'none';
 if(tst&&sel!=='*')q('shows').textContent='Typed test text (live score paused)';
 q('nm').textContent=sel==='*'?'All cabinets':d.name;
 q('idh').textContent=sel==='*'?'':'ID '+d.id+'   address '+d.mac;
 if(document.activeElement!==q('txt')&&!dirty) q('txt').value=ss.text;
 seg('lk',d.link&3);seg('lg',d.link>>2);seg('cs',CH);seg('tp',d.ident);
 q('lg').style.display=n3&&(d.link&3)?'':'none';q('chC').style.display=n3?'':'none';
 q('flipbox').style.display=n3?'none':'';q('mapbox').style.display=n3?'':'none';q('omap').value=d.flip;
 q('lkh').textContent=linkHint(d);q('tph').textContent=TH[d.ident];
 q('msglbl').textContent=gr.length>1?'Message ('+gr.map(function(c){return 'ABC'.charAt(c)}).join(' + ')+' joined)':'Message - channel '+L;
 q('pl').textContent='Panel layout - channel '+L;
 q('brl').textContent='Brightness - channel '+L;
 q('winfo').textContent=ss.text.length+' chars';
 q('fit').textContent=sel==='*'?'applies to all':
   (d.sent>3&&d.ack===0?'NOT REACHING RECEIVER':(d.on?'online':'offline'));
 q('pxv').textContent=cc.px;q('pyv').textContent=cc.py;
 q('gridprev').innerHTML=gridHTML(cc,L);q('ordh').textContent=ordHint(cc);
 sw('sw_serp',cc.serp);sw('sw_right',cc.right);sw('sw_below',cc.below);sw('sw_rev',cc.rev);
 sizeui(ss.szpx,surfH(d,ss),surfH0(d));yui(ss.yoff);seg('md',ss.mode);
 seg('bld',ss.bold|0);
 if(FONTS.length){q('fnt').value=ss.font;fonthint(d,ss)}
 q('spd').value=500-ss.speed;q('spdv').textContent=ss.speed+' ms/step';
 q('br').value=cc.bright;q('brv').textContent=cc.bright+'%';
 sw('sw_flip',d.flip);q('spi').value=d.spi;q('spiv').textContent=d.spi+' MHz';
 q('st').textContent='id      '+d.id+'\nmac     '+d.mac+d.c.map(function(c,i){
  return '\n'+'ABC'.charAt(i)+'       '+c.px+'x'+c.py+' panels ('+(32*c.px)+'x'+(16*c.py)+' px)'}).join('')+'\nsent    '+d.sent+'\nacked   '+d.ack+
  '\nfailed  '+d.fail+'\nrx up   '+d.rxup+'s'}
q('devs').onclick=function(e){var b=e.target.closest('.dev');if(!b)return;
 discard();sel=b.getAttribute('data-id');poll()};
q('cs').onclick=function(e){if(e.target.tagName!=='BUTTON')return;
 discard();CH=parseInt(e.target.getAttribute('data-v'),10);seg('cs',CH);draw({devs:D,up:0})};
q('lk').onclick=function(e){if(e.target.tagName!=='BUTTON')return;
 var d=cur(),v=+e.target.getAttribute('data-v');if(!d)return;
 send('link='+(v&&nch(d)>2?v+4*(d.link>>2):v))};
q('lg').onclick=function(e){if(e.target.tagName!=='BUTTON')return;
 var d=cur();if(!d||!(d.link&3))return;
 send('link='+((d.link&3)+4*e.target.getAttribute('data-v')))};
// Text taller than the wall is cut off, and a character the font does not
// have is not drawn: warn about both here.
function fonthint(d,ss){
 var f=FONTS[ss.font];if(!f){q('fnth').textContent='';return}
 var px=surfH0(d),mp=surfH(d,ss);
 var msg=[];
 if(mp>px)msg.push(mp+' px tall, display is '+px+' px - will be cut off');
 else if(mp<12)msg.push('only '+mp+' px tall - small letters are hard to read');
 var bad='',t=q('txt').value;
 for(var i=0;i<t.length;i++){var cc=t.charCodeAt(i);if(cc===32)continue;
  if(cc<f.f||cc>=f.f+f.c){if(bad.indexOf(t.charAt(i))<0)bad+=t.charAt(i)}}
 if(bad)msg.push('no glyph in this font for: '+bad);
 if(msg.length){q('fnth').className='hint warn';q('fnth').textContent=msg.join('  -  ')}
 else{q('fnth').className='hint';
  q('fnth').textContent='text '+mp+' px tall'}}
q('fnt').onchange=function(){send('font='+q('fnt').value)};
var dirty=false;
function discard(){dirty=false;q('snd').className='sendbtn';q('snd').textContent='Send'}
function sendText(){discard();
 send('text='+encodeURIComponent(q('txt').value))}
q('snd').onclick=sendText;
q('live').onclick=function(){send('untest=1')};
q('txt').onkeydown=function(e){if(e.key==='Enter'){e.preventDefault();sendText()}};
q('txt').oninput=function(){dirty=true;q('snd').className='sendbtn dirty';q('snd').textContent='Send (not sent yet)';};
['sz','md','bld'].forEach(function(id){q(id).onclick=function(e){
 if(e.target.tagName!=='BUTTON')return;var v=e.target.getAttribute('data-v');
 seg(id,v);send({sz:'szpx=',md:'mode=',bld:'bold='}[id]+v)}});
document.querySelectorAll('.step button').forEach(function(b){b.onclick=function(){
 var d=cur();if(!d)return;var cc=d.c[CH],a=b.getAttribute('data-a'),px=cc.px,py=cc.py;
 if(a==='px+')px++;if(a==='px-')px--;if(a==='py+')py++;if(a==='py-')py--;
 send('px='+px+'&py='+py)}});
[['sw_serp','serp'],['sw_right','right'],['sw_below','below'],['sw_rev','rev']]
 .forEach(function(p){q(p[0]).onclick=function(){var d=cur();if(!d)return;
  send(p[1]+'='+(d.c[CH][p[1]]?0:1))}});
// Identify makes every physical panel show its OWN chain number whatever
// the order says, so: run identify, read the wall, then tap cells here until
// this grid matches what the wall shows.
q('gridprev').onclick=function(e){
 var td=e.target;while(td&&td.tagName!=='TD')td=td.parentNode;
 if(!td)return;
 var m=parseInt(td.getAttribute('data-m'),10);
 if(!SEL||SEL===m){SEL=(SEL===m?0:m);poll();return}
 var a=SEL;SEL=0;send('swap='+a+','+m)};
q('ordrst').onclick=function(){SEL=0;send('ordreset=1')};
q('sw_flip').onclick=function(){var d=cur();if(!d)return;send('flip='+(d.flip?0:1))};
q('omap').onchange=function(){send('flip='+q('omap').value)};
q('tp').onclick=function(e){if(e.target.tagName!=='BUTTON')return;
 send('ident='+e.target.getAttribute('data-v'))};
q('spd').oninput=function(){var v=500-q('spd').value;q('spdv').textContent=v+' ms/step';
 lazy('s',function(){return 'speed='+(500-q('spd').value)},120)};
q('br').oninput=function(){q('brv').textContent=q('br').value+'%';
 lazy('b',function(){return 'bright='+q('br').value},120)};
q('spi').oninput=function(){q('spiv').textContent=q('spi').value+' MHz';
 lazy('f',function(){return 'spi='+q('spi').value},250)};
q('disc').onclick=function(){fetch('/discover').then(function(r){return r.json()}).then(draw)};
q('forget').onclick=function(){if(sel===null||sel==='*')return;
 fetch('/forget?id='+encodeURIComponent(sel)).then(function(r){return r.json()}).then(function(j){sel=null;draw(j)})};
q('resend').onclick=function(){fetch('/push?id='+encodeURIComponent(sel===null?'*':sel)).then(function(r){return r.json()}).then(draw)};
q('sav').onclick=function(){fetch('/save').then(function(){var b=q('sav'),o=b.textContent;
 b.textContent='Saved';setTimeout(function(){b.textContent=o},1200)})};
q('advt').onclick=function(){var p=q('panel'),o=p.style.display==='block';
 p.style.display=o?'none':'block';q('advt').innerHTML=(o?'&#9656;':'&#9662;')+' Advanced'};
function poll(){var a=document.activeElement;
 if(a===q('txt'))return;
 fetch('/devs').then(function(r){return r.json()}).then(draw)
 .catch(function(){q('dot').className='dot off';q('sub').textContent='no connection'})}
fetch('/fonts').then(function(r){return r.json()}).then(function(a){
 var h='';a.forEach(function(f){FONTS[f.i]=f;h+='<option value="'+f.i+'">'+f.n+'</option>'});
 q('fnt').innerHTML=h;poll()}).catch(function(){});
// Not while the page is in the background: it would only keep the board busy.
poll(); setInterval(function(){if(!document.hidden)poll()},2000);
document.addEventListener('visibilitychange',function(){if(!document.hidden)poll()});
</script></body></html>)HTML";
