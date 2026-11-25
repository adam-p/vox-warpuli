// Opens the freeze prototype in headless Edge at phone width, clicks the Carrier,
// Pitch and Freeze controls and reads back the state; taps the button; saves a
// screenshot and any console errors.
//   node browser_check.mjs <build dir> <out dir>
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import {spawn} from 'node:child_process';

const [root, out] = process.argv.slice(2);
fs.mkdirSync(out, {recursive: true});
const types = {'.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm', '.wav': 'audio/wav'};
const server = http.createServer((req, res) => {
  const file = path.join(root, req.url === '/' ? 'index.html' : req.url.split('?')[0]);
  if (!fs.existsSync(file)) { res.writeHead(404); res.end(); return; }
  let body = fs.readFileSync(file);
  if (file.endsWith('index.html')) {
    body = '<!doctype html><html><head><meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1,viewport-fit=cover"><link rel=icon href="data:,"><style>[hidden]{display:none!important}body{margin:0}</style></head><body>' + body + '</body></html>';
  }
  res.writeHead(200, {'content-type': types[path.extname(file)] || 'application/octet-stream'});
  res.end(body);
}).listen(8767);

const edge = spawn('C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe', [
  '--headless=new', '--remote-debugging-port=9335', '--autoplay-policy=no-user-gesture-required',
  `--user-data-dir=${path.join(out, 'profile')}`, '--no-first-run', 'about:blank',
], {stdio: 'ignore'});

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let target;
for (let i = 0; i < 60 && !target; ++i) {
  await sleep(250);
  try {
    const list = await (await fetch('http://127.0.0.1:9335/json')).json();
    target = list.find((t) => t.type === 'page');
  } catch { /* Not up yet. */ }
}
const ws = new WebSocket(target.webSocketDebuggerUrl);
await new Promise((r) => { ws.onopen = r; });
let id = 0;
const pending = new Map();
const problems = [];
ws.onmessage = (e) => {
  const m = JSON.parse(e.data);
  if (m.id && pending.has(m.id)) { pending.get(m.id)(m.result); pending.delete(m.id); }
  if (m.method === 'Runtime.exceptionThrown') problems.push(m.params.exceptionDetails.text + ' ' + (m.params.exceptionDetails.exception?.description || ''));
  if (m.method === 'Log.entryAdded' && m.params.entry.level === 'error') problems.push(m.params.entry.text);
  if (m.method === 'Runtime.consoleAPICalled' && m.params.type === 'error') problems.push(JSON.stringify(m.params.args));
};
const call = (method, params = {}) => new Promise((r) => { const n = ++id; pending.set(n, r); ws.send(JSON.stringify({id: n, method, params})); });
const evaluate = async (expression) => (await call('Runtime.evaluate', {expression, returnByValue: true, awaitPromise: true})).result.value;

await call('Page.enable'); await call('Runtime.enable'); await call('Log.enable');
await call('Emulation.setDeviceMetricsOverride', {width: 390, height: 844, deviceScaleFactor: 2, mobile: true});
await call('Page.navigate', {url: 'http://127.0.0.1:8767/'});
await sleep(1500);
await evaluate(`document.getElementById('start').click()`);
await sleep(2500);

const pressed = (id) => `[...document.querySelectorAll('#${id} button')].filter((b) => b.getAttribute('aria-pressed') === 'true').map((b) => b.textContent).join('/')`;
const state = () => evaluate(`JSON.stringify({carrier: ${pressed('carrier-options')}, pitch: ${pressed('pitch-options')}, freeze: ${pressed('freeze-options')}, shown: document.getElementById('carrier').textContent + ' / ' + document.getElementById('pitch-source').textContent, a: document.getElementById('a-freeze').innerText, knob: document.querySelector('[data-pot="2"] .value').textContent})`);
const click = async (row, index) => { await evaluate(`document.querySelectorAll('#${row} button')[${index}].click()`); await sleep(300); };
console.log('start   ', await state());
await click('carrier-options', 2); console.log('noise   ', await state());
await click('pitch-options', 1); console.log('voice   ', await state());
await click('pitch-options', 0);
await click('carrier-options', 0);
await click('freeze-options', 1); console.log('freeze  ', await state());
await click('freeze-options', 0); console.log('unfreeze', await state());

// The on-screen button, by pointer events.
const pointer = (type) => `document.getElementById('button').dispatchEvent(new PointerEvent('${type}', {pointerId: 1, bubbles: true}))`;
const down = () => evaluate(`(() => { const b = document.getElementById('button'); b.setPointerCapture = () => {}; ${pointer('pointerdown')}; })()`);
const up = () => evaluate(pointer('pointerup'));
await down(); await sleep(60); await up(); await sleep(400); console.log('tap     ', await state());
await down(); await sleep(60); await up(); await sleep(400); console.log('tap     ', await state());
await down(); await sleep(50); await up(); await sleep(60); await down(); await sleep(50); await up(); await sleep(500); console.log('double  ', await state());
await down(); await sleep(1300); await up(); await sleep(400); console.log('hold    ', await state());

const tests = await evaluate(`document.getElementById('test-controls').innerText`);
console.log('tests:', tests.replace(/\s+/g, ' '));
const wide = await evaluate(`document.documentElement.scrollWidth + ' / ' + innerWidth`);
console.log('page width / window:', wide);
await evaluate(`document.getElementById('direct').scrollIntoView({block: 'center'})`);
await sleep(300);
const shot = await call('Page.captureScreenshot', {format: 'png'});
fs.writeFileSync(path.join(out, 'controls.png'), Buffer.from(shot.data, 'base64'));
console.log('problems:', problems.length ? problems : 'none');
edge.kill();
server.close();
process.exit(0);
