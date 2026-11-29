// =====================================================================
//  dashboard.h -- web page for kline_listener (served at http://192.168.4.1/)
// ---------------------------------------------------------------------
//  The page is static; it polls /status.json every second and posts
//  commands to /cmd?c=<command>. Same command set as the serial port.
// =====================================================================
#pragma once

static const char LISTENER_PAGE[] = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>K-line listener</title>
<style>
 :root{color-scheme:light dark;--bg:#f4f3f0;--card:#fcfcfb;--line:#e4e2dc;--ink:#0b0b0b;--muted:#6b6a66;--good:#006300;--warn:#8a5a00;--bad:#b02a2a}
 @media(prefers-color-scheme:dark){:root{--bg:#111110;--card:#1a1a19;--line:#2e2e2b;--ink:#f0efec;--muted:#9a9990;--good:#4cc84c;--warn:#fab219;--bad:#ef7a7a}}
 body{margin:0;background:var(--bg);color:var(--ink);font:15px/1.45 system-ui,sans-serif}
 main{max-width:640px;margin:0 auto;padding:16px}
 h1{font-size:19px;margin:0 0 4px} .muted{color:var(--muted);font-size:13px}
 .card{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:14px 16px;margin:12px 0}
 .row{display:flex;gap:12px;flex-wrap:wrap} .row>div{flex:1;min-width:120px}
 .v{font-size:28px;font-weight:600} .u{color:var(--muted);font-size:14px}
 .state{font-weight:600} .pulled_up{color:var(--good)} .mid,.low{color:var(--warn)} .no_battery{color:var(--bad)}
 pre{margin:0;font:12px/1.5 ui-monospace,Menlo,monospace;white-space:pre-wrap;max-height:300px;overflow:auto}
 button,select{font:inherit;padding:6px 10px;border-radius:8px;border:1px solid var(--line);background:var(--card);color:var(--ink)}
</style></head><body><main>
<h1>K-line listener</h1><div class="muted" id="meta">connecting...</div>
<div class="card"><div class="row">
 <div><div class="muted">Battery (pin 16)</div><span class="v" id="batt">-</span> <span class="u">V</span></div>
 <div><div class="muted">K-line (pin 7)</div><span class="v" id="k">-</span> <span class="u">V</span></div>
 <div><div class="muted">Pin 7 / pin 16</div><span class="v" id="ratio">-</span> <span class="u">%</span></div>
</div><p class="state" id="state">-</p><div class="muted" id="help"></div></div>
<div class="card"><div class="row">
 <div><div class="muted">Frames heard</div><span class="v" id="frames">0</span></div>
 <div><div class="muted">5-baud inits</div><span class="v" id="inits">0</span></div>
 <div><div class="muted">Fast-init pulses</div><span class="v" id="wakeups">0</span></div>
</div>
<p>UART speed <select id="baud"><option>10400</option><option>9600</option><option>4800</option></select>
 <button onclick="cmd('clear')">Clear log</button></p></div>
<div class="card"><div class="muted">Event log (newest last)</div><pre id="log"></pre></div>
<p class="muted">Listen-only: this probe never transmits. A low pin 7 is inconclusive, not "not connected".</p>
</main><script>
const $=id=>document.getElementById(id);
function cmd(c){fetch('/cmd?c='+encodeURIComponent(c)).then(poll)}
$('baud').onchange=e=>cmd('baud '+e.target.value);
async function poll(){try{const s=await (await fetch('/status.json')).json();
 $('batt').textContent=s.batt.toFixed(2);$('k').textContent=s.k.toFixed(2);
 $('ratio').textContent=Math.round(s.ratio*100);$('state').textContent=s.state.replace('_',' ');
 $('state').className='state '+s.state;$('help').textContent=s.help;
 $('frames').textContent=s.frames;$('inits').textContent=s.inits;$('wakeups').textContent=s.wakeups;
 if(document.activeElement!==$('baud'))$('baud').value=s.baud;
 $('log').textContent=s.log.join('\n');$('meta').textContent='up '+s.uptime+' s, UART '+s.baud+' baud';
}catch(e){$('meta').textContent='no connection to the probe'}}
poll();setInterval(poll,1000);
</script></body></html>)HTML";
