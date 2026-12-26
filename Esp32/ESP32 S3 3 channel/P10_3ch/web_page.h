/* =====================================================================
   web_page.h - the control page (HTML + CSS + JavaScript in one string)
   ---------------------------------------------------------------------
   Rules when editing:
     * It is one C++ raw string with the delimiter HTML. Never type the
       closing delimiter (a right bracket, then HTML, then a double quote)
       inside the page.
     * Everything stays inline. The board has no internet, so no CDN links,
       web fonts or external images.
     * The page talks to the board only through the URLs listed in web.h.
     * After a change, re-flash the board.
   ===================================================================== */
#pragma once
#include <Arduino.h>

static const char PAGE[] PROGMEM = R"HTML(<!doctype html><html><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>P10 3-Channel Display</title><style>
*{box-sizing:border-box}
body{margin:0 auto;max-width:640px;padding:16px;background:#0d1117;color:#e6edf3;
font:16px/1.45 -apple-system,system-ui,"Segoe UI",Roboto,sans-serif}
h1{font-size:19px;margin:0 0 3px;display:flex;align-items:center;gap:9px}
.dot{width:9px;height:9px;border-radius:50%;background:#3fb950;flex:none}.dot.off{background:#f85149}
.sub{color:#8b949e;font-size:13px;margin:0 0 16px}
.card{background:#161b22;border:1px solid #30363d;border-radius:12px;padding:14px;margin-bottom:12px}
label{display:block;font-size:12px;color:#8b949e;margin:0 0 8px;letter-spacing:.06em;text-transform:uppercase}
.hint{color:#8b949e;font-size:13px;margin:8px 0 0}
.warn{color:#d29922;font-size:13px;margin:8px 0 0}
input[type=text]{width:100%;padding:13px;font-size:19px;border-radius:9px;border:1px solid #30363d;background:#0d1117;color:#fff}
input[type=text]:focus{outline:0;border-color:#1f6feb}
select{width:100%;padding:11px;font-size:15px;border-radius:9px;border:1px solid #30363d;background:#0d1117;color:#e6edf3}
input[type=range]{width:100%;accent-color:#1f6feb}
.seg{display:flex;gap:6px;flex-wrap:wrap}
.seg button{flex:1;min-width:58px;padding:11px 6px;font-size:14px;border:1px solid #30363d;background:#0d1117;
color:#8b949e;border-radius:9px;cursor:pointer;touch-action:manipulation}
.seg button.on{background:#1f6feb;border-color:#1f6feb;color:#fff}
.btns{display:flex;gap:8px;margin-top:10px}
.btns button,.send{flex:1;padding:12px;font-size:15px;border:0;border-radius:9px;background:#21262d;color:#e6edf3;cursor:pointer}
.send{width:100%;margin-top:8px;color:#8b949e}.send.dirty{background:#238636;color:#fff}
.btns .alt{background:#1f6feb;color:#fff}.btns .bad{background:#6e2a2a;color:#fff}
.rv{display:flex;justify-content:space-between;font-size:12px;color:#8b949e;margin-top:4px}
.row{display:flex;align-items:center;gap:10px;margin:8px 0}.row>span{width:74px;flex:none;color:#8b949e;font-size:13px}
.row input{flex:1}.row b{width:48px;text-align:right;font-weight:600;font-size:14px}
.half{display:flex;gap:12px}.half>div{flex:1}
.step{display:flex;align-items:center;gap:10px}
.step button,.nudge button{width:46px;padding:10px 0;font-size:21px;border:1px solid #30363d;background:#0d1117;
color:#e6edf3;border-radius:9px;cursor:pointer;touch-action:manipulation}
.step span{min-width:30px;text-align:center;font-size:18px}
.nudge{display:flex;gap:8px;align-items:center}.nudge button{width:auto;flex:1;font-size:15px}
.sw{display:flex;justify-content:space-between;align-items:center;margin:8px 0;font-size:14px}
.sw button{min-width:62px;padding:8px;border-radius:9px;border:1px solid #30363d;background:#0d1117;color:#8b949e;cursor:pointer}
.sw button.on{background:#238636;border-color:#238636;color:#fff}
table.grid{border-collapse:separate;border-spacing:3px;margin:10px 0 0}
table.grid td{min-width:40px;height:34px;text-align:center;background:#0d1117;border:1px solid #30363d;border-radius:6px;
font-size:13px;color:#e6edf3;cursor:pointer;user-select:none}
table.grid td.sel{background:#1f6feb;border-color:#1f6feb}
.lay{display:grid;grid-template-columns:repeat(5,1fr);gap:6px}
.lay button{padding:8px 2px;border:1px solid #30363d;background:#0d1117;color:#8b949e;border-radius:9px;cursor:pointer;font-size:12px}
.lay button.on{background:#1f6feb;border-color:#1f6feb;color:#fff}
.lay i{display:flex;gap:2px;justify-content:center;margin-bottom:5px}
.lay i b{height:10px;background:currentColor;border-radius:2px;opacity:.85}
details summary{cursor:pointer;color:#8b949e;font-size:13px;letter-spacing:.06em;text-transform:uppercase}
@media(max-width:420px){.lay button{font-size:11px}}
</style></head><body>
<h1><span class="dot" id="dot"></span>P10 3-Channel Display</h1>
<p class="sub" id="sub">connecting...</p>

<div class="card">
<label>Layout: how the three outputs are used</label>
<div class="lay" id="lay">
<button data-v="0"><i><b style="width:8px"></b><b style="width:8px"></b><b style="width:8px"></b></i>A | B | C</button>
<button data-v="1"><i><b style="width:17px"></b><b style="width:8px"></b></i>A+B | C</button>
<button data-v="2"><i><b style="width:8px"></b><b style="width:17px"></b></i>A | B+C</button>
<button data-v="3"><i><b style="width:17px"></b><b style="width:8px"></b></i>A+C | B</button>
<button data-v="4"><i><b style="width:28px"></b></i>A+B+C</button>
</div>
<label style="margin-top:14px">Joined outputs sit</label>
<div class="seg" id="dir"><button data-v="0">Side by side</button><button data-v="1">Stacked</button><button data-v="2">Mirror</button></div>
<p class="hint" id="layh">&nbsp;</p>
</div>

<div class="card">
<label>Display</label>
<div class="seg" id="stabs"></div>
<p class="hint" id="sinfo">&nbsp;</p>
<label style="margin-top:14px" for="txt">Message</label>
<input type="text" id="txt" maxlength="150" placeholder="type here" autocomplete="off">
<button type="button" id="snd" class="send">Send</button>
<label style="margin-top:14px">Movement</label>
<div class="seg" id="md"><button data-v="0">Auto</button><button data-v="1">Still</button><button data-v="2">Scroll</button></div>
<div class="row"><span>Scroll speed</span><input type="range" id="spd" min="0" max="490"><b id="spdv"></b></div>
<label style="margin-top:12px">Text height</label>
<div class="seg" id="sz"><button data-v="0">Fit</button><button data-v="8">8</button><button data-v="11">11</button>
<button data-v="16">16</button><button data-v="24">24</button><button data-v="30">30</button></div>
<div class="row"><button class="szb" id="szm" style="width:46px;padding:10px 0;font-size:21px;border:1px solid #30363d;background:#0d1117;color:#e6edf3;border-radius:9px">&minus;</button>
<input type="range" id="szr" min="3" max="32"><button class="szb" id="szp" style="width:46px;padding:10px 0;font-size:21px;border:1px solid #30363d;background:#0d1117;color:#e6edf3;border-radius:9px">+</button></div>
<p class="hint" id="szh">&nbsp;</p>
<label style="margin-top:12px">Text position</label>
<div class="nudge"><button id="yup">Up</button><button id="yct">Centre</button><button id="ydn">Down</button></div>
<p class="hint" id="yh">&nbsp;</p>
<label style="margin-top:12px" for="fnt">Font</label>
<select id="fnt"></select>
<p class="warn" id="fwarn" style="display:none"></p>
</div>

<div class="card">
<label>Brightness</label>
<div class="row"><span>All</span><input type="range" id="bra" min="1" max="100" value="100"><b id="brav"></b></div>
<div id="brs"></div>
</div>

<div class="card">
<label>Panels on each output</label>
<div class="seg" id="cs"><button data-v="0">A</button><button data-v="1">B</button><button data-v="2">C</button></div>
<div class="half" style="margin-top:12px">
<div><div class="rv" style="margin:0 0 6px"><span>ACROSS</span></div>
<div class="step"><button data-a="px-">&minus;</button><span id="pxv">1</span><button data-a="px+">+</button></div></div>
<div><div class="rv" style="margin:0 0 6px"><span>DOWN</span></div>
<div class="step"><button data-a="py-">&minus;</button><span id="pyv">1</span><button data-a="py+">+</button></div></div>
</div>
<p class="hint" id="pinfo">&nbsp;</p>
<div id="gridprev"></div><p class="hint" id="ordh">&nbsp;</p>
<div class="sw"><span>Cable snakes back each row</span><button id="sw_serp">off</button></div>
<div class="sw"><span>Chain starts at the right</span><button id="sw_right">off</button></div>
<div class="sw"><span>Chain starts on the bottom row</span><button id="sw_below">off</button></div>
<div class="sw"><span>Reverse whole order</span><button id="sw_rev">off</button></div>
<div class="btns"><button id="ordrst" class="alt">Reset order</button></div>
</div>

<div class="card">
<label>Test patterns</label>
<div class="seg" id="tst"><button data-v="0">Off</button><button data-v="1">Identify panels</button>
<button data-v="2">All LEDs on</button><button data-v="3">Panel edges</button></div>
<p class="hint">Identify puts each panel's real chain number on it. Tap two cells in the grid above until it matches the wall, then press Save.</p>
</div>

<div class="card">
<details><summary>Wiring and speed</summary>
<label style="margin-top:12px">Which socket each channel uses</label>
<div class="row"><span>Channel A</span><select id="map0"><option value="0">Output 1</option><option value="1">Output 2</option><option value="2">Output 3</option></select></div>
<div class="row"><span>Channel B</span><select id="map1"><option value="0">Output 1</option><option value="1">Output 2</option><option value="2">Output 3</option></select></div>
<div class="row"><span>Channel C</span><select id="map2"><option value="0">Output 1</option><option value="1">Output 2</option><option value="2">Output 3</option></select></div>
<p class="hint">Each channel needs its own socket, so choosing one that is in use swaps the two channels. Use this when ribbons were plugged in the wrong order, instead of moving them.</p>
<label style="margin-top:14px">Clock speed</label>
<input type="range" id="clk" min="1" max="5" value="3">
<div class="rv"><span>1 slowest</span><span id="clkv"></span><span>5 fastest</span></div>
<p class="hint">Lower it if the picture is speckled or the ribbon is long. Higher gives a faster refresh.</p>
</details>
</div>

<div class="card">
<div class="btns" style="margin-top:0"><button id="sav" class="alt">Save now</button><button id="dflt" class="bad">Erase all settings</button></div>
<p class="hint">Changes are saved by themselves a few seconds after the last one.</p>
<pre id="st" style="margin:10px 0 0;color:#8b949e;font-size:12px;white-space:pre-wrap"></pre>
</div>

<script>
var S=null,SF=0,CH=0,FONTS=[],tmr={},dirty=false,SEL=0,SZ={v:0,until:0};
function q(i){return document.getElementById(i)}
function esc(s){return String(s).replace(/[&<>"']/g,function(c){return '&#'+c.charCodeAt(0)+';'})}
function api(p){return fetch('/set?'+p).then(function(r){return r.json()}).then(draw)
 .catch(function(){q('dot').className='dot off';q('sub').textContent='no connection'})}
function lazy(k,f,ms){clearTimeout(tmr[k]);tmr[k]=setTimeout(function(){api(f())},ms)}
function seg(id,v){var b=q(id).getElementsByTagName('button');
 for(var i=0;i<b.length;i++)b[i].className=(b[i].getAttribute('data-v')==''+v)?'on':''}
function sw(id,v){var b=q(id);b.className=v?'on':'';b.textContent=v?'on':'off'}
function holdbtn(id,fn){var el=q(id),t=0,iv=0;function stop(){clearTimeout(t);clearInterval(iv)}
 el.onpointerdown=function(e){e.preventDefault();fn();t=setTimeout(function(){iv=setInterval(fn,110)},450)};
 el.onpointerup=stop;el.onpointerleave=stop;el.onpointercancel=stop}
function sp(){return 's='+SF}
function cp(){return 'c='+CH}

/* ---- text ---- */
function sent(){dirty=false;q('snd').className='send';q('snd').textContent='Send'}
function show(i){SF=i;sent();q('txt').blur()}   /* another display: drop what was typed for the last one */
function sendText(){sent();
 api(sp()+'&text='+encodeURIComponent(q('txt').value))}
q('snd').onclick=sendText;
q('txt').onkeydown=function(e){if(e.key==='Enter'){e.preventDefault();sendText()}};
q('txt').oninput=function(){dirty=true;q('snd').className='send dirty';q('snd').textContent='Send (not sent yet)'};
q('md').onclick=function(e){if(e.target.tagName==='BUTTON')api(sp()+'&mode='+e.target.getAttribute('data-v'))};
q('spd').oninput=function(){var v=500-q('spd').value;q('spdv').textContent=v+' ms';lazy('spd',function(){return sp()+'&speed='+v},150)};

/* ---- size and position ---- */
function szset(v){SZ.v=v;SZ.until=Date.now()+700;q('szr').value=v;seg('sz',v);q('szh').textContent=v+' px tall';
 lazy('sz',function(){return sp()+'&szpx='+v},120)}
function szstep(d){var m=Math.max(8,S.sf[SF].h),b=Date.now()<SZ.until?SZ.v:(S.sf[SF].szpx||S.sf[SF].px);
 szset(Math.max(3,Math.min(m,b+d)))}
q('sz').onclick=function(e){if(e.target.tagName!=='BUTTON')return;var v=+e.target.getAttribute('data-v');
 if(v===0){SZ.until=0;seg('sz',0);api(sp()+'&szpx=0')}else szset(v)};
q('szr').oninput=function(){szset(+this.value)};
holdbtn('szm',function(){szstep(-1)});holdbtn('szp',function(){szstep(1)});
holdbtn('yup',function(){api(sp()+'&ydy=-1')});holdbtn('ydn',function(){api(sp()+'&ydy=1')});
q('yct').onclick=function(){api(sp()+'&yoff=0')};
q('fnt').onchange=function(){api(sp()+'&font='+q('fnt').value)};

/* ---- layout ---- */
q('lay').onclick=function(e){var b=e.target.closest('button');if(b){show(0);api('layout='+b.getAttribute('data-v'))}};
q('dir').onclick=function(e){if(e.target.tagName==='BUTTON')api('dir='+e.target.getAttribute('data-v'))};
q('stabs').onclick=function(e){if(e.target.tagName!=='BUTTON')return;show(+e.target.getAttribute('data-v'));draw(S)};

/* ---- brightness ---- */
q('bra').oninput=function(){q('brav').textContent=q('bra').value+'%';lazy('bra',function(){return 'ball='+q('bra').value},150)};

/* ---- panels ---- */
q('cs').onclick=function(e){if(e.target.tagName!=='BUTTON')return;CH=+e.target.getAttribute('data-v');SEL=0;draw(S)};
document.querySelectorAll('.step button').forEach(function(b){b.onclick=function(){
 var c=S.ch[CH],a=b.getAttribute('data-a'),px=c.px,py=c.py;
 if(a==='px+')px++;if(a==='px-')px--;if(a==='py+')py++;if(a==='py-')py--;
 if(px<1||py<1||px*py>32)return;api(cp()+'&px='+px+'&py='+py)}});
['serp','right','below','rev'].forEach(function(k){q('sw_'+k).onclick=function(){api(cp()+'&'+k+'='+(S.ch[CH][k]?0:1))}});
q('ordrst').onclick=function(){SEL=0;api(cp()+'&ordreset=1')};
q('gridprev').onclick=function(e){var td=e.target;while(td&&td.tagName!=='TD')td=td.parentNode;if(!td)return;
 var m=+td.getAttribute('data-m');if(!SEL||SEL===m){SEL=(SEL===m?0:m);draw(S);return}
 var a=SEL;SEL=0;api(cp()+'&swap='+a+','+m)};
function gridHTML(c,L){var h='<table class="grid">';
 for(var gy=0;gy<c.py;gy++){h+='<tr>';for(var gx=0;gx<c.px;gx++){var m=(c.ord[gy*c.px+gx]|0)+1;
  h+='<td data-m="'+m+'"'+(SEL===m?' class="sel"':'')+'>'+L+m+'</td>'}h+='</tr>'}return h+'</table>'}

/* ---- tests, wiring, saving ---- */
q('tst').onclick=function(e){if(e.target.tagName==='BUTTON')api('test='+e.target.getAttribute('data-v'))};
/* The board only accepts three different sockets, so the channel that had the chosen one gets this channel's old one. */
function mapSet(i,v){var m=S.map.slice(),k=m.indexOf(v);m[k]=m[i];m[i]=v;api('map='+m)}
[0,1,2].forEach(function(i){q('map'+i).onchange=function(){mapSet(i,+this.value)}});
q('clk').oninput=function(){lazy('clk',function(){return 'clk='+q('clk').value},200)};
q('sav').onclick=function(){fetch('/save').then(function(){var b=q('sav'),o=b.textContent;b.textContent='Saved';setTimeout(function(){b.textContent=o},1200)})};
q('dflt').onclick=function(){var b=q('dflt');if(b.getAttribute('data-arm')!=='1'){b.setAttribute('data-arm','1');b.textContent='Tap again to erase';
 setTimeout(function(){b.setAttribute('data-arm','0');b.textContent='Erase all settings'},3000);return}
 fetch('/defaults').then(function(){q('sub').textContent='restarting...'})};

/* ---- drawing the page from the board's state ---- */
var LAYH=['Three separate displays.','A and B are one display, C is separate.','B and C are one display, A is separate.','A and C are one display, B is separate.','All three are one display.'];
function draw(j){
 if(!j||!j.sf)return;S=j;q('dot').className='dot';
 if(SF>=j.sf.length)SF=0;
 q('sub').textContent='Wi-Fi '+j.ap+'  |  '+j.cl+' connected  |  '+j.fps+' Hz  |  up '+j.up+'s';
 seg('lay',j.layout);seg('dir',j.dir);q('layh').textContent=LAYH[j.layout]+(j.layout&&j.dir===2?' Mirror repeats the first output on the others.':'');
 var h='';for(var i=0;i<j.sf.length;i++)h+='<button data-v="'+i+'"'+(i===SF?' class="on"':'')+'>'+esc(j.sf[i].name)+'</button>';
 q('stabs').innerHTML=h;
 var s=j.sf[SF];
 q('sinfo').textContent='Display '+s.name+': '+s.w+' x '+s.h+' LEDs'+(s.scroll?', scrolling':'');
 if(!dirty&&document.activeElement!==q('txt'))q('txt').value=s.text;
 seg('md',s.mode);q('spd').value=500-s.speed;q('spdv').textContent=s.speed+' ms';
 if(Date.now()>=SZ.until){q('szr').max=Math.max(8,s.h);q('szr').value=s.px;seg('sz',s.szpx);
  q('szh').textContent=s.szpx?s.szpx+' px tall':'Fit: '+s.px+' px tall, one blank row above and below'}
 q('yh').textContent=s.yoff===0?'centred':Math.abs(s.yoff)+(Math.abs(s.yoff)===1?' row ':' rows ')+(s.yoff>0?'down':'up')+' from centre';
 if(FONTS.length){q('fnt').value=s.font;var f=FONTS[s.font],w=q('fwarn'),m='';
  if(f){
   var bad=[];for(var k=0;k<s.text.length;k++){var cc=s.text.charCodeAt(k),ch1=s.text.charAt(k);
    if(cc>32&&cc<f.f&&bad.indexOf(ch1)<0)bad.push(ch1)}
   if(bad.length)m='This font has no glyph for: '+bad.join(' ')+'  (digits and a few symbols only)';
   else if(!s.szpx&&f.h>s.h)m='This font is '+f.h+' px tall and the display is '+s.h+' px: Fit shrinks it, so it looks rougher than a font made for this height.'}
  w.style.display=m?'':'none';w.textContent=m}
 if(document.activeElement!==q('bra')){var b0=j.ch[0].bright,same=b0===j.ch[1].bright&&b0===j.ch[2].bright;
  if(same)q('bra').value=b0;q('brav').textContent=same?b0+'%':'mixed'}
 var b='';for(var c2=0;c2<3;c2++){b+='<div class="row"><span>Channel '+'ABC'.charAt(c2)+'</span><input type="range" min="1" max="100" value="'+j.ch[c2].bright+'" data-c="'+c2+'"><b>'+j.ch[c2].bright+'%</b></div>'}
 if(!q('brs').contains(document.activeElement)){q('brs').innerHTML=b;
  var r=q('brs').getElementsByTagName('input');
  for(var k2=0;k2<r.length;k2++)r[k2].oninput=function(){var c3=this.getAttribute('data-c'),v=this.value;this.nextSibling.textContent=v+'%';
   lazy('br'+c3,function(){return 'c='+c3+'&bright='+v},150)}}
 seg('cs',CH);var c=j.ch[CH],L='ABC'.charAt(CH);
 q('pxv').textContent=c.px;q('pyv').textContent=c.py;
 q('pinfo').textContent='Output '+L+': '+c.px*c.py+' panel(s), '+c.w+' x '+c.h+' LEDs'+(c.ok?'':'  - NO MEMORY, channel is dark');
 q('gridprev').innerHTML=gridHTML(c,L);
 q('ordh').textContent=SEL?'now tap where panel '+SEL+' should go':(c.custom?'custom order':'cable path order')+' - tap two panels to swap them';
 sw('sw_serp',c.serp);sw('sw_right',c.right);sw('sw_below',c.below);sw('sw_rev',c.rev);
 seg('tst',j.test);
 for(var m2=0;m2<3;m2++)q('map'+m2).value=j.map[m2];
 q('clk').value=j.clk;q('clkv').textContent=j.clk;
 q('st').textContent='free memory '+j.heap+' bytes\nrow period '+j.phase+' us';
}
function poll(){fetch('/state').then(function(r){return r.json()}).then(draw).catch(function(){q('dot').className='dot off';q('sub').textContent='no connection'})}
fetch('/fonts').then(function(r){return r.json()}).then(function(a){FONTS=a;var h='';
 for(var i=0;i<a.length;i++)h+='<option value="'+i+'">'+esc(a[i].n)+'  ('+a[i].h+' px'+(a[i].f===48?', digits':'')+')</option>';
 q('fnt').innerHTML=h;poll()}).catch(function(){});
poll();setInterval(poll,2000);
</script></body></html>)HTML";
