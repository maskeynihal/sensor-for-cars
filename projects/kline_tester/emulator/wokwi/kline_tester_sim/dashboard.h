// =====================================================================
//  dashboard.h -- web page for kline_tester (served at http://192.168.4.1/)
// ---------------------------------------------------------------------
//  Static page; polls /status.json every second, sends commands to
//  /cmd?c=<command> (same commands as the serial port).
// =====================================================================
#pragma once

static const char TESTER_PAGE[] = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>K-line tester</title>
<style>
 :root{color-scheme:light dark;--bg:#f4f3f0;--card:#fcfcfb;--line:#e4e2dc;--ink:#0b0b0b;--muted:#6b6a66;--good:#006300;--warn:#8a5a00}
 @media(prefers-color-scheme:dark){:root{--bg:#111110;--card:#1a1a19;--line:#2e2e2b;--ink:#f0efec;--muted:#9a9990;--good:#4cc84c;--warn:#fab219}}
 body{margin:0;background:var(--bg);color:var(--ink);font:15px/1.45 system-ui,sans-serif}
 main{max-width:680px;margin:0 auto;padding:16px}
 h1{font-size:19px;margin:0 0 4px} .muted{color:var(--muted);font-size:13px}
 .card{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:14px 16px;margin:12px 0}
 .row{display:flex;gap:12px;flex-wrap:wrap} .row>div{flex:1;min-width:110px}
 .v{font-size:26px;font-weight:600} .u{color:var(--muted);font-size:14px}
 .open{color:var(--good);font-weight:600} .closed{color:var(--warn);font-weight:600}
 pre{margin:0;font:12px/1.5 ui-monospace,Menlo,monospace;white-space:pre-wrap;max-height:340px;overflow:auto}
 button,input{font:inherit;padding:6px 10px;border-radius:8px;border:1px solid var(--line);background:var(--card);color:var(--ink)}
 input{width:9em} .btns{display:flex;gap:8px;flex-wrap:wrap;margin-top:8px}
</style></head><body><main>
<h1>K-line tester</h1><div class="muted" id="meta">connecting...</div>
<div class="card"><div class="row">
 <div><div class="muted">Battery (pin 16)</div><span class="v" id="batt">-</span> <span class="u">V</span></div>
 <div><div class="muted">K-line (pin 7)</div><span class="v" id="k">-</span> <span class="u">V</span></div>
 <div><div class="muted">Bus</div><span class="v" id="idle">-</span></div>
</div></div>
<div class="card"><div class="muted">Now</div><div id="state" class="v" style="font-size:18px">-</div>
 <div id="session" class="closed">no session</div>
 <div class="btns"><button onclick="cmd('check')">Check line</button>
 <button onclick="cmd('sweep quick')">Quick sweep</button><button onclick="cmd('sweep full')">Full sweep</button>
 <button onclick="cmd('stop')">Stop</button></div>
 <div class="btns"><input id="arg" placeholder="33 or 33 9600"><button onclick="cmd('init5 '+val())">5-baud init</button>
 <button onclick="cmd('fast '+val())">Fast init</button></div>
 <div class="btns"><input id="req" placeholder="21 01"><button onclick="cmd('send '+document.getElementById('req').value)">Send (read-only)</button></div>
</div>
<div class="card"><div class="muted">Event log (newest last)</div><pre id="log"></pre></div>
<p class="muted">Read-only: only read services are sent. Clear-codes (04, 14) and every write/actuate service are refused.</p>
</main><script>
const $=id=>document.getElementById(id);const val=()=>$('arg').value.trim();
function cmd(c){fetch('/cmd?c='+encodeURIComponent(c)).then(poll)}
async function poll(){try{const s=await (await fetch('/status.json')).json();
 $('batt').textContent=s.batt.toFixed(2);$('k').textContent=s.k.toFixed(2);$('idle').textContent=s.idle?'idle':'low';
 $('state').textContent=s.state+(s.sweeping?' (attempt '+s.attempt+'/'+s.attempts+')':'');
 $('session').textContent=s.session?('session open: '+s.method+' addr 0x'+s.addr.toString(16).padStart(2,'0')+', '+s.proto+', keywords '+s.kb+', '+s.baud+' baud'):'no session';
 $('session').className=s.session?'open':'closed';
 $('log').textContent=s.log.join('\n');$('meta').textContent='up '+s.uptime+' s, UART '+s.baud+' baud';
}catch(e){$('meta').textContent='no connection to the tester'}}
poll();setInterval(poll,1000);
</script></body></html>)HTML";
