#pragma once
#include <Arduino.h>

static const char WEB_PAGE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="id">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>HD785 Inject</title>
<style>
*{box-sizing:border-box}
[hidden]{display:none!important}
body{margin:0;height:100vh;height:100dvh;display:flex;flex-direction:column;gap:12px;padding:12px;background:#11161d;color:#dce3ea;font:15px system-ui,sans-serif}
header,.row{display:flex;flex-wrap:wrap;align-items:end;gap:10px}
header{align-items:center}
h1{font-size:18px;margin:0 auto 0 0}
button,select,input{font:inherit;color:inherit;background:#1d2631;border:1px solid #3a4757;border-radius:6px;padding:8px 12px;min-height:40px}
button{cursor:pointer}
button:disabled{opacity:.45;cursor:default}
button:focus-visible,select:focus-visible,input:focus-visible{outline:2px solid #6cb4ff;outline-offset:1px}
button[aria-pressed=true],.go{background:#1766b5;border-color:#1766b5;color:#fff}
label{display:flex;flex-direction:column;gap:4px;font-size:13px;color:#a3b1c0}
label.check{flex-direction:row;align-items:center}
label.check input{min-height:0}
input[type=number]{width:100px}
#status{font-size:14px;color:#a3b1c0;font-variant-numeric:tabular-nums}
#status b{color:#dce3ea}
.warn{margin:0;font-size:13px;color:#f0c36a}
#error{color:#ff8f87;font-size:14px}
#log{flex:1;min-height:160px;overflow:auto;background:#090c10;border:1px solid #2a3542;border-radius:6px;padding:10px;font:13px/1.5 Consolas,monospace;white-space:pre-wrap;overflow-wrap:anywhere}
.rx{color:#7fd992}.tx{color:#7fbcff}.bad{color:#ff8f87}.sys{color:#f0c36a}
</style>
</head>
<body>
<header>
  <h1>HD785 Inject</h1>
  <button id="m-vhms" aria-pressed="false">VHMS</button>
  <button id="m-plm" aria-pressed="false">PLM</button>
</header>

<div id="p-vhms" class="row" hidden>
  <label>Skenario
    <select id="v-sc">
      <option value="Normal">Normal: jawab semua</option>
      <option value="Silent">Silent: tidak menjawab</option>
      <option value="BadCrc">BadCrc: CRC data salah</option>
      <option value="StopAfter">StopAfter: berhenti setelah waktu tertentu</option>
    </select></label>
  <label id="v-stopbox" hidden>Berhenti (dtk)<input id="v-stop" type="number" min="1" max="86400" value="60"></label>
  <button id="v-apply" class="go">Terapkan</button>
</div>

<div id="p-plm" class="row" hidden>
  <label>Skenario
    <select id="p-sc">
      <option value="LinkTest">Tes koneksi: hanya frame rusak</option>
      <option value="Normal">Normal: data valid</option>
      <option value="BadBcc">BadBcc: rusak, lalu valid</option>
      <option value="Duplicate">Duplicate: valid dua kali</option>
      <option value="Truncated">Truncated: terputus, lalu valid</option>
    </select></label>
  <label>Siklus<input id="p-count" type="number" min="1" max="1000" value="1"></label>
  <label>Jeda (dtk)<input id="p-int" type="number" min="1" max="86400" value="60"></label>
  <button id="p-start" class="go">Kirim</button>
  <button id="p-stop">Berhenti</button>
</div>

<p class="warn">Data dummy. Jika perangkat uji online, data ini bisa masuk ke server.</p>
<div id="status">Menghubungkan...</div>
<div id="error" role="alert"></div>

<div class="row">
  <label class="check"><input id="auto" type="checkbox" checked>Gulir otomatis</label>
  <button id="clear">Bersihkan</button>
  <button id="save">Simpan log</button>
</div>
<div id="log" tabindex="0" aria-label="Serial monitor"></div>

<script>
const $ = id => document.getElementById(id);
let since = 0, boot = 0, mode = '', needTime = true;

async function post(url, data) {
  $('error').textContent = '';
  try {
    const r = await fetch(url, {method: 'POST', body: new URLSearchParams(data || {})});
    if (!r.ok) throw new Error(await r.text());
    return true;
  } catch (e) { $('error').textContent = 'Gagal: ' + e.message; return false; }
}
function localMs() { const d = new Date(); return d.getTime() - d.getTimezoneOffset() * 60000; }

function addLine(text) {
  const div = document.createElement('div');
  const body = text.slice(text.indexOf(' ') + 1);
  div.className = body.startsWith('!!') || body.includes('crcOk=False') ? 'bad'
    : body.startsWith('RX') || body.startsWith('OK') ? 'rx'
    : body.startsWith('TX') ? 'tx' : body.startsWith('==') ? 'sys' : '';
  div.textContent = text;
  $('log').append(div);
  while ($('log').childElementCount > 1000) $('log').firstChild.remove();
}

function render(s) {
  if (s.mode !== mode) {
    mode = s.mode;
    for (const m of ['vhms', 'plm']) {
      $('m-' + m).setAttribute('aria-pressed', m === mode);
      $('p-' + m).hidden = m !== mode;
    }
    $('v-sc').value = s.vhms;
    $('v-stopbox').hidden = s.vhms !== 'StopAfter';
  }
  $('p-start').disabled = s.running;
  $('p-stop').disabled = !s.running;
  const last = s.lastRx < 0 ? 'belum ada' : s.lastRx + ' dtk lalu';
  const parts = mode === 'vhms'
    ? [['Skenario', s.vhms], ['Request', s.requests], ['Dijawab', s.answers], ['CRC salah', s.crcErrors]]
    : [['Status', s.running ? 'mengirim' : 'diam'], ['Siklus', s.done + '/' + s.total], ['NAK', s.naks]];
  parts.push(['RX', s.rx + ' B'], ['TX', s.tx + ' B'], ['RX terakhir', last]);
  $('status').replaceChildren(...parts.flatMap(([k, v]) => {
    const b = document.createElement('b'); b.textContent = v; return [k + ': ', b, '   '];
  }));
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
  } catch (e) { $('status').textContent = 'Terputus dari ESP32, mencoba lagi...'; }
  setTimeout(poll, 500);
}

$('m-vhms').onclick = () => post('/api/mode', {mode: 'vhms'});
$('m-plm').onclick = () => post('/api/mode', {mode: 'plm'});
$('v-sc').onchange = () => { $('v-stopbox').hidden = $('v-sc').value !== 'StopAfter'; };
$('v-apply').onclick = () => post('/api/vhms', {scenario: $('v-sc').value, stop: $('v-stop').value});
$('p-start').onclick = () => post('/api/plm/start', {scenario: $('p-sc').value, count: $('p-count').value, interval: $('p-int').value});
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
