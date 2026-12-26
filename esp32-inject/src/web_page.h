#pragma once
#include <Arduino.h>

static const char WEB_PAGE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="id">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>HD785 Inject</title>
<style>
:root{--bg:#14171a;--panel:#1e2327;--line:#343c43;--text:#eef1f3;--dim:#a4afb8;--accent:#ffc21a;--ok:#5fd38d;--bad:#ff8a80;--tx:#84c5f4}
*{box-sizing:border-box}
[hidden]{display:none!important}
body{margin:0;min-height:100vh;min-height:100dvh;background:var(--bg);color:var(--text);font:16px/1.45 system-ui,"Segoe UI",Roboto,sans-serif}
main{max-width:1080px;min-height:100vh;min-height:100dvh;margin:auto;padding:16px;display:flex;flex-direction:column;gap:16px}
header{display:flex;align-items:center;justify-content:space-between;gap:12px;flex-wrap:wrap}
h1{font-size:22px;line-height:1.2;margin:0}
#conn{display:flex;align-items:center;gap:8px;font-size:14px;color:var(--dim)}
#conn::before{content:"";width:10px;height:10px;border-radius:50%;background:var(--dim)}
#conn.ok{color:var(--ok)}#conn.ok::before{background:var(--ok)}
#conn.bad{color:var(--bad)}#conn.bad::before{background:var(--bad)}
button,input{font:inherit;color:inherit;min-height:44px;border-radius:8px;border:1px solid var(--line);background:transparent;padding:8px 16px}
button{cursor:pointer;font-weight:600}
button:hover:not(:disabled){border-color:var(--dim)}
button:disabled{opacity:.4;cursor:default}
:focus-visible{outline:2px solid var(--accent);outline-offset:2px}
.tabs{display:grid;grid-template-columns:1fr 1fr;gap:4px;padding:4px;background:var(--panel);border-radius:12px}
.tabs button{border-color:transparent;color:var(--dim)}
.tabs button[aria-pressed=true]{background:var(--accent);color:#1a1600}
.panel{background:var(--panel);border-radius:12px;padding:16px;display:flex;flex-direction:column;gap:16px}
.panel p{margin:0;color:var(--dim);font-size:15px;max-width:65ch}
.controls{display:flex;flex-wrap:wrap;align-items:end;gap:12px}
label{display:flex;flex-direction:column;gap:4px;font-size:14px;color:var(--dim)}
label input{width:120px;color:var(--text);background:var(--bg)}
.primary{background:var(--accent);border-color:var(--accent);color:#1a1600;min-width:160px}
dl{display:grid;grid-template-columns:repeat(4,1fr);gap:12px;margin:0;padding-top:16px;border-top:1px solid var(--line)}
dt{font-size:13px;color:var(--dim)}
dd{margin:0;font-size:22px;font-weight:600;font-variant-numeric:tabular-nums}
#error{color:var(--bad);font-size:15px}
#error:empty{display:none}
.monitor{flex:1;display:flex;flex-direction:column;border:1px solid var(--line);border-radius:12px;overflow:hidden;min-height:320px}
.bar{display:flex;align-items:center;flex-wrap:wrap;gap:8px;padding:8px 8px 8px 16px;background:var(--panel)}
h2{font-size:16px;margin:0 auto 0 0}
.bar button{min-height:36px;padding:4px 12px;font-size:14px}
.bar label{flex-direction:row;align-items:center;gap:6px;min-height:36px}
.bar input{width:18px;height:18px;min-height:0;margin:0;accent-color:var(--accent)}
#log{flex:1 1 0;min-height:260px;overflow:auto;padding:12px 16px;background:#0c0e10;color:var(--dim);font:13px/1.6 ui-monospace,Consolas,"Roboto Mono",monospace;overflow-wrap:anywhere}
.rx{color:var(--text)}.tx{color:var(--tx)}.sys{color:var(--accent)}
.good{color:var(--ok);font-weight:600}.fail{color:var(--bad);font-weight:600}
@media(max-width:560px){
  dl{grid-template-columns:1fr 1fr}
  .controls>*{flex:1 1 40%}label input{width:100%}.primary{flex-basis:100%}
  .bar input{width:18px}
}
</style>
</head>
<body>
<main>
<header>
  <h1>HD785 Inject</h1>
  <div id="conn" role="status">Menghubungkan</div>
</header>

<nav class="tabs" aria-label="Pilih data">
  <button id="m-vhms" aria-pressed="false">VHMS</button>
  <button id="m-plm" aria-pressed="false">PLM</button>
</nav>

<section id="p-vhms" class="panel" hidden>
  <p>Sambungkan ke RS232-2. Data sensor dikirim otomatis setiap kali perangkat meminta.</p>
  <div class="controls"><button id="v-toggle"></button></div>
  <dl>
    <div><dt>Request masuk</dt><dd id="v-req">0</dd></div>
    <div><dt>Data dikirim</dt><dd id="v-ans">0</dd></div>
    <div><dt>CRC salah</dt><dd id="v-crc">0</dd></div>
    <div><dt>Request terakhir</dt><dd id="v-last">-</dd></div>
  </dl>
</section>

<section id="p-plm" class="panel" hidden>
  <p>Sambungkan ke RS232-1. Muatan mulai 88,0 t dan naik 0,7 t setiap siklus.</p>
  <div class="controls">
    <label>Jumlah siklus<input id="p-count" type="number" inputmode="numeric" min="1" max="1000" value="1"></label>
    <label>Jeda (detik)<input id="p-int" type="number" inputmode="numeric" min="1" max="86400" value="60"></label>
    <button id="p-start" class="primary">Inject data</button>
    <button id="p-stop" hidden>Hentikan</button>
  </div>
  <dl>
    <div><dt>Siklus</dt><dd id="p-done">0/0</dd></div>
    <div><dt>Total berhasil</dt><dd id="p-sent">0</dd></div>
    <div><dt>Byte dikirim</dt><dd id="p-tx">0</dd></div>
    <div><dt>Byte diterima</dt><dd id="p-rx">0</dd></div>
  </dl>
</section>

<div id="error" role="alert"></div>

<section class="monitor">
  <div class="bar">
    <h2>Serial monitor</h2>
    <label><input id="auto" type="checkbox" checked>Gulir otomatis</label>
    <button id="save">Simpan</button>
    <button id="clear">Bersihkan</button>
  </div>
  <div id="log" tabindex="0" aria-label="Isi serial monitor"></div>
</section>
</main>

<script>
const $ = id => document.getElementById(id);
let since = 0, boot = 0, mode = '', vhmsOn = true, needTime = true;

async function post(url, data) {
  $('error').textContent = '';
  try {
    const r = await fetch(url, {method: 'POST', body: new URLSearchParams(data || {})});
    if (!r.ok) throw new Error(await r.text());
    return true;
  } catch (e) { $('error').textContent = 'Gagal: ' + e.message; return false; }
}
function localMs() { const d = new Date(); return d.getTime() - d.getTimezoneOffset() * 60000; }

const KINDS = {'!!': 'fail', 'OK': 'good', 'RX': 'rx', 'TX': 'tx', '==': 'sys'};
function addLine(text) {
  const div = document.createElement('div');
  div.className = KINDS[text.substr(text.indexOf(' ') + 1, 2)] || '';
  div.textContent = text;
  $('log').append(div);
  while ($('log').childElementCount > 1000) $('log').firstChild.remove();
}

function setConn(cls, text) {
  if ($('conn').textContent !== text) $('conn').textContent = text;
  $('conn').className = cls;
}

function render(s) {
  if (s.mode !== mode) {
    mode = s.mode;
    for (const m of ['vhms', 'plm']) {
      $('m-' + m).setAttribute('aria-pressed', m === mode);
      $('p-' + m).hidden = m !== mode;
    }
  }
  vhmsOn = s.vhmsOn;
  $('v-toggle').textContent = vhmsOn ? 'Hentikan inject' : 'Mulai inject';
  $('v-toggle').className = vhmsOn ? '' : 'primary';
  $('v-req').textContent = s.requests;
  $('v-ans').textContent = s.answers;
  $('v-crc').textContent = s.crcErrors;
  $('v-last').textContent = s.lastReq < 0 ? '-' : s.lastReq + ' dtk';

  $('p-start').disabled = s.running;
  $('p-start').textContent = s.running ? 'Mengirim' : 'Inject data';
  $('p-stop').hidden = !s.running;
  $('p-done').textContent = s.done + '/' + s.total;
  $('p-sent').textContent = s.plmSent;
  $('p-tx').textContent = s.tx;
  $('p-rx').textContent = s.rx;

  if (mode === 'vhms') {
    if (!vhmsOn) setConn('', 'Inject berhenti');
    else if (s.lastReq >= 0 && s.lastReq < 60) setConn('ok', 'Perangkat terhubung');
    else setConn('', 'Menunggu perangkat');
  } else if (s.plmResult === 1) setConn('ok', 'Inject berhasil');
  else if (s.plmResult === 2) setConn('bad', 'Inject gagal');
  else setConn('', s.running ? 'Mengirim' : 'Siap');
}

async function poll() {
  try {
    const r = await fetch('/api/state?since=' + since + '&boot=' + boot, {signal: AbortSignal.timeout(4000)});
    const s = await r.json();
    if (s.boot !== boot) { boot = s.boot; needTime = true; }
    if (needTime) needTime = !await post('/api/time', {t: localMs()});
    since = s.seq;
    s.lines.forEach(addLine);
    if (s.lines.length && $('auto').checked) $('log').scrollTop = $('log').scrollHeight;
    render(s);
  } catch (e) { setConn('bad', 'Terputus dari simulator'); }
  setTimeout(poll, 500);
}

$('m-vhms').onclick = () => post('/api/mode', {mode: 'vhms'});
$('m-plm').onclick = () => post('/api/mode', {mode: 'plm'});
$('v-toggle').onclick = () => post('/api/vhms', {on: vhmsOn ? 0 : 1});
$('p-start').onclick = () => post('/api/plm/start', {count: $('p-count').value, interval: $('p-int').value});
$('p-stop').onclick = () => post('/api/plm/stop');
$('clear').onclick = () => $('log').replaceChildren();
$('save').onclick = () => {
  const text = [...$('log').children].map(d => d.textContent).join('\r\n');
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([text], {type: 'text/plain'}));
  a.download = 'inject-log.txt';
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 1000);
};
poll();
</script>
</body>
</html>
)HTML";
