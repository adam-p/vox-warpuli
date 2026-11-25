// Opens the hold+Timbre prototype in headless Edge at phone width: counts the test controls and
// headings, checks for horizontal scroll, moves a few controls and reads the output level, and
// saves screenshots and any console errors.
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
}).listen(8768);

const edge = spawn('C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe', [
  '--headless=new', '--remote-debugging-port=9336', '--autoplay-policy=no-user-gesture-required',
  `--user-data-dir=${path.join(out, 'profile')}`, '--no-first-run', 'about:blank',
], {stdio: 'ignore'});

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let target;
for (let i = 0; i < 60 && !target; ++i) {
  await sleep(250);
  try {
    const list = await (await fetch('http://127.0.0.1:9336/json')).json();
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
await call('Emulation.setDeviceMetricsOverride', {width: 390, height: 844, deviceScaleFactor: 3, mobile: true});
await call('Page.navigate', {url: 'http://127.0.0.1:8768/'});
await sleep(1500);
await evaluate(`document.getElementById('start').click()`);
await sleep(2500);

console.log('controls', await evaluate(`document.querySelectorAll('#test-controls input[type=range]').length + ' sliders, ' + document.querySelectorAll('#test-controls .options').length + ' option rows, ' + document.querySelectorAll('#test-controls .test-heading').length + ' headings: ' + [...document.querySelectorAll('#test-controls .test-heading')].map((h) => h.textContent).join(', ')`));
console.log('page width', await evaluate(`document.documentElement.scrollWidth + ' of ' + window.innerWidth`));
const output = () => evaluate(`document.getElementById('output-level') ? document.getElementById('output-level').textContent : [...document.querySelectorAll('.meter, [id*=level]')].map((e) => e.id + ':' + e.textContent).join(' | ')`);
console.log('output', await output());
// Move the sibilance slider and the talking string, and read the state message's levels.
const setSlider = async (label, value) => evaluate(`(() => { const s = [...document.querySelectorAll('#test-controls input[type=range]')].find((i) => i.getAttribute('aria-label') === '${label}'); s.value = ${value}; s.dispatchEvent(new Event('input')); return s.nextElementSibling.textContent; })()`);
console.log('sibilance ->', await setSlider('sibilance', 0));
console.log('pulse width ->', await setSlider('pulse width', 1));
await evaluate(`[...document.querySelectorAll('#test-controls .options button')].find((b) => b.textContent === 'talking string').click()`);
await sleep(1500);
console.log('string pressed', await evaluate(`[...document.querySelectorAll('#test-controls .options button')].find((b) => b.textContent === 'talking string').getAttribute('aria-pressed')`));
console.log('copy settings has tests', await evaluate(`typeof testSettings !== 'undefined' ? testSettings.length : 'n/a'`));
await evaluate(`document.getElementById('tests').scrollIntoView()`);
await sleep(300);
const shot = await call('Page.captureScreenshot', {format: 'png', captureBeyondViewport: false});
fs.writeFileSync(path.join(out, 'tests.png'), Buffer.from(shot.data, 'base64'));
console.log('input 1 sources', await evaluate(`[...document.querySelectorAll('#input-1-options button')].map((b) => b.textContent).join(', ')`));
console.log('status', await evaluate(`document.getElementById('status') ? document.getElementById('status').textContent : '?'`));
console.log('problems', problems.length ? problems : 'none');
ws.close();
edge.kill();
server.close();
process.exit(0);
