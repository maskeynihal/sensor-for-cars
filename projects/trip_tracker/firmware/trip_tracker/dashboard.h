// =====================================================================
//  dashboard.h  --  /api/status JSON builder + the dashboard HTML page
// ---------------------------------------------------------------------
//  buildStatusJson() is a pure function: snapshot in, JSON text out into a
//  caller-owned buffer (no heap). Unknown values (NaN, no fix) are JSON
//  null, never 0, so the page cannot show a fake reading.
//  Safe to include twice (inline functions, internal-linkage constants).
// =====================================================================
#pragma once
#include <Arduino.h>  // PROGMEM
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define STATUS_JSON_MAX 640  // bytes reserved for the JSON reply (typical ~450, worst case ~520)

struct StatusSnapshot {
  unsigned long upS;
  const char *gps;        // NO_DATA / NO_FIX / FIX / STALE
  bool fix;               // gps == FIX
  int sats;
  float hdop;             // NAN = unknown
  double lat, lon;        // last good position, NAN = none yet
  float kmh;              // NAN unless FIX (STALE: last value, see fix flag)
  float course;
  float altM;
  long utcHms;            // -1 unknown
  const char *acc;        // UNCAL / OK / FAULT_RAIL / FAULT_RANGE
  bool uncal;
  float gx, gy, gz;       // filtered g, NAN when faulted
  double distM;
  float maxKmh;
  unsigned long movingS;
  uint32_t ev[4];         // BRAKE, ACCEL, CORNER_L, CORNER_R
  float maxGLon, maxGLat; // peak |longitudinal| / |lateral| g this trip
  const char *lastEvent;  // "" = none
  float supplyV;          // NAN = not fitted / out of range
};

struct JsonOut {
  char *p;
  size_t cap;
  size_t len;
  bool ok;
};

inline void jAppend(JsonOut &o, const char *fmt, ...) {
  if (!o.ok) return;
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(o.p + o.len, o.cap - o.len, fmt, ap);
  va_end(ap);
  if (n < 0 || (size_t)n >= o.cap - o.len) { o.ok = false; return; }
  o.len += (size_t)n;
}

// "key":<number|null>,
inline void jNum(JsonOut &o, const char *key, double v, int decimals) {
  if (isnan(v) || isinf(v)) jAppend(o, "\"%s\":null,", key);
  else jAppend(o, "\"%s\":%.*f,", key, decimals, v);
}

// "key":"text", -- text must not contain quotes/backslashes (all ours are fixed tokens)
inline void jStr(JsonOut &o, const char *key, const char *v) { jAppend(o, "\"%s\":\"%s\",", key, v ? v : ""); }

// Returns the JSON length, or -1 if it did not fit in `cap`.
inline int buildStatusJson(char *buf, size_t cap, const StatusSnapshot &s) {
  if (!buf || cap < 2) return -1;
  JsonOut o = {buf, cap, 0, true};
  jAppend(o, "{");
  jAppend(o, "\"up_s\":%lu,", s.upS);
  jStr(o, "gps", s.gps);
  jAppend(o, "\"fix\":%s,", s.fix ? "true" : "false");
  jAppend(o, "\"sats\":%d,", s.sats);
  jNum(o, "hdop", s.hdop, 1);
  jNum(o, "lat", s.lat, 6);
  jNum(o, "lon", s.lon, 6);
  jNum(o, "kmh", s.kmh, 1);
  jNum(o, "crs", s.course, 0);
  jNum(o, "alt", s.altM, 0);
  if (s.utcHms >= 0)
    jAppend(o, "\"utc\":\"%02ld:%02ld:%02ld\",", s.utcHms / 10000, (s.utcHms / 100) % 100, s.utcHms % 100);
  else
    jAppend(o, "\"utc\":null,");
  jStr(o, "acc", s.acc);
  jAppend(o, "\"uncal\":%s,", s.uncal ? "true" : "false");
  jNum(o, "gx", s.gx, 2);
  jNum(o, "gy", s.gy, 2);
  jNum(o, "gz", s.gz, 2);
  jNum(o, "dist_km", s.distM / 1000.0, 3);
  jNum(o, "max_kmh", s.maxKmh, 1);
  jAppend(o, "\"moving_s\":%lu,", s.movingS);
  jAppend(o, "\"ev\":{\"brake\":%lu,\"accel\":%lu,\"corner_l\":%lu,\"corner_r\":%lu},", (unsigned long)s.ev[0],
          (unsigned long)s.ev[1], (unsigned long)s.ev[2], (unsigned long)s.ev[3]);
  jAppend(o, "\"max_g\":{");
  jNum(o, "lon", s.maxGLon, 2);
  jNum(o, "lat", s.maxGLat, 2);
  if (o.ok) o.p[o.len - 1] = '}';  // replace the trailing comma
  jAppend(o, ",");
  jStr(o, "last_event", s.lastEvent);
  jNum(o, "vsup", s.supplyV, 1);
  if (!o.ok) return -1;
  o.p[o.len - 1] = '}';  // replace the trailing comma
  return (int)o.len;
}

// ---- the page (served at "/"). Polls /api/status every 500 ms. ----
static const char DASH_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>trip_tracker</title>
<style>
body{margin:0;font-family:system-ui,sans-serif;background:#111;color:#eee}
main{max-width:480px;margin:auto;padding:12px}
.card{background:#1d1d1d;border-radius:10px;padding:10px 12px;margin:8px 0}
#spd{font-size:88px;font-weight:700;line-height:1;text-align:center}
#unit{text-align:center;color:#999}
.row{display:flex;justify-content:space-between;margin:3px 0}
.k{color:#999}
.ok{color:#4c4}.warn{color:#fb3}.bad{color:#f55}
canvas{display:block;margin:auto;background:#000;border-radius:50%}
a{color:#6af}
small{color:#777}
</style></head><body><main>
<div class="card"><div id="spd">--</div><div id="unit">km/h</div>
<div class="row"><span id="gps" class="warn">GPS: --</span><span id="sats"></span></div></div>
<div class="card">
<div class="row"><span class="k">Position</span><a id="pos" href="#" target="_blank">--</a></div>
<div class="row"><span class="k">Heading</span><span id="crs">--</span></div>
<div class="row"><span class="k">UTC</span><span id="utc">--</span></div>
<small>Map link opens once the phone is back online.</small></div>
<div class="card">
<div class="row"><span class="k">Trip</span><span id="dist">--</span></div>
<div class="row"><span class="k">Max speed</span><span id="max">--</span></div>
<div class="row"><span class="k">Moving</span><span id="mov">--</span></div>
<div class="row"><span class="k">Brake / Accel</span><span id="ev1">--</span></div>
<div class="row"><span class="k">Corner L / R</span><span id="ev2">--</span></div>
<div class="row"><span class="k">Last event</span><span id="last">--</span></div>
<div class="row"><span class="k">Peak g long / lat</span><span id="pk">--</span></div></div>
<div class="card"><div class="row"><span class="k">Accel</span><span id="acc">--</span></div>
<canvas id="ball" width="220" height="220"></canvas>
<div class="row"><span id="gxy">--</span><span id="gz"></span></div></div>
<div class="card"><div class="row"><span class="k">Link</span><span id="link" class="warn">connecting</span></div></div>
</main><script>
const $=id=>document.getElementById(id);
const f=(v,d)=>v===null||v===undefined?'--':Number(v).toFixed(d);
function ball(x,y){const c=$('ball'),g=c.getContext('2d'),r=c.width/2,s=r*0.9;
g.clearRect(0,0,c.width,c.height);g.strokeStyle='#444';g.lineWidth=1;
[0.5,1].forEach(k=>{g.beginPath();g.arc(r,r,s*k,0,7);g.stroke();});
g.beginPath();g.moveTo(r-s,r);g.lineTo(r+s,r);g.moveTo(r,r-s);g.lineTo(r,r+s);g.stroke();
g.fillStyle='#777';g.font='10px sans-serif';g.fillText('1 g',r+s*0.72,r-4);
if(x===null||y===null)return;
// lateral (left +) -> screen left; longitudinal (forward +) -> screen up
let px=-y,py=-x;const m=Math.hypot(px,py);if(m>1.2){px*=1.2/m;py*=1.2/m;}
g.fillStyle=m>0.35?'#f55':'#4c4';g.beginPath();g.arc(r+px*s,r+py*s,9,0,7);g.fill();}
function show(d){
const st=d.gps;$('spd').textContent=d.fix?f(d.kmh,0):(st==='STALE'&&d.kmh!==null?f(d.kmh,0)+'?':'--');
const gs=$('gps');gs.className=d.fix?'ok':(st==='NO_DATA'?'bad':'warn');
gs.textContent=st==='NO_DATA'?'GPS: no data':st==='NO_FIX'?'GPS: searching':st==='STALE'?'GPS: stale':'GPS: fix';
$('sats').textContent=d.sats+' sats  hdop '+f(d.hdop,1);
if(d.lat!==null&&d.lon!==null){const a=$('pos');a.textContent=f(d.lat,6)+', '+f(d.lon,6);
a.href='https://www.openstreetmap.org/?mlat='+d.lat+'&mlon='+d.lon+'#map=17/'+d.lat+'/'+d.lon;}
$('crs').textContent=d.crs===null?'--':f(d.crs,0)+'°';$('utc').textContent=d.utc||'--';
$('dist').textContent=f(d.dist_km,2)+' km';$('max').textContent=f(d.max_kmh,0)+' km/h';
$('mov').textContent=Math.floor(d.moving_s/60)+' min';
$('ev1').textContent=d.ev.brake+' / '+d.ev.accel;$('ev2').textContent=d.ev.corner_l+' / '+d.ev.corner_r;
$('last').textContent=d.last_event||'--';
$('pk').textContent=d.max_g?f(d.max_g.lon,2)+' / '+f(d.max_g.lat,2):'--';
const ac=$('acc');ac.textContent=d.acc+(d.uncal?' (uncal)':'');ac.className=d.acc.indexOf('FAULT')===0?'bad':(d.uncal?'warn':'ok');
$('gxy').textContent='long '+f(d.gx,2)+'  lat '+f(d.gy,2);$('gz').textContent='z '+f(d.gz,2);
ball(d.gx,d.gy);}
let busy=false;
async function poll(){if(busy)return;busy=true;
try{const r=await fetch('/api/status',{cache:'no-store'});show(await r.json());
$('link').textContent='live';$('link').className='ok';}
catch(e){$('link').textContent='lost';$('link').className='bad';}
busy=false;}
ball(null,null);setInterval(poll,500);poll();
</script></body></html>
)HTML";
