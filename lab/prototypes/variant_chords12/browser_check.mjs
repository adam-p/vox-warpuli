// Opens a prototype page in headless Edge at phone width (device scale
// factors 1 and 3), starts it, and reads back the zone, the Timbre help and
// the test controls; moves its first slider; saves screenshots and any console
// errors.
//   node browser_check.mjs <build dir> <out dir>
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import {spawn} from 'node:child_process';

const [root, out] = process.argv.slice(2);
fs.mkdirSync(out, {recursive: true});
const types = {'.html': 'text/html', '.js': 'text/javascript', '.wasm': 'application/wasm', '.flac': 'audio/flac', '.wav': 'audio/wav'};
const server = http.createServer((req, res) => {
  const file = path.join(root, req.url === '/' ? 'index.html' : decodeURIComponent(req.url.split('?')[0]));
  if (!fs.existsSync(file)) { res.writeHead(404); res.end(); return; }
  let body = fs.readFileSync(file);
  // A fragment gets the artifact host's wrapper; a whole document is served as it is.
  if (file.endsWith('index.html') && !body.toString('utf8', 0, 15).toLowerCase().startsWith('<!doctype')) {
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
  if (m.method === 'Log.entryAdded' && m.params.entry.level === 'error') problems.push(`${m.params.entry.text} ${m.params.entry.url || ''}`);
  if (m.method === 'Runtime.consoleAPICalled' && m.params.type === 'error') problems.push(JSON.stringify(m.params.args));
};
const call = (method, params = {}) => new Promise((r) => { const n = ++id; pending.set(n, r); ws.send(JSON.stringify({id: n, method, params})); });
const evaluate = async (expression) => (await call('Runtime.evaluate', {expression, returnByValue: true, awaitPromise: true})).result.value;

await call('Page.enable'); await call('Runtime.enable'); await call('Log.enable');
for (const scale of [1, 3]) {
  await call('Emulation.setDeviceMetricsOverride', {width: 390, height: 844, deviceScaleFactor: scale, mobile: true});
  await call('Page.navigate', {url: 'http://127.0.0.1:8768/'});
  await sleep(1500);
  await evaluate(`localStorage.clear()`);
  await call('Page.navigate', {url: 'http://127.0.0.1:8768/'});
  await sleep(1500);
  await evaluate(`document.getElementById('start').click()`);
  await sleep(3000);
  console.log(`scale ${scale}: model`, await evaluate(`document.getElementById('a-model').innerText`));
  console.log('  start overlay display after the tap:', await evaluate(`getComputedStyle(document.getElementById('start')).display`));
  console.log('  status:', await evaluate(`document.getElementById('status').innerText`));
  console.log('  help starts:', (await evaluate(`document.getElementById('t-help').innerText`)).slice(0, 90));
  console.log('  tests:', (await evaluate(`document.getElementById('test-controls').innerText`)).replace(/\s+/g, ' '));
  console.log('  page width / window:', await evaluate(`document.documentElement.scrollWidth + ' / ' + innerWidth`));
  const slider = `document.querySelector('#test-controls input[type=range]')`;
  await evaluate(`(() => { const s = ${slider}; s.value = s.min; s.dispatchEvent(new Event('input', {bubbles: true})); })()`);
  await sleep(300);
  console.log('  first slider at its minimum:', (await evaluate(`document.getElementById('test-controls').innerText`)).replace(/\s+/g, ' '));
  await evaluate(`document.getElementById('test-controls').scrollIntoView({block: 'center'})`);
  await sleep(300);
  const shot = await call('Page.captureScreenshot', {format: 'png'});
  fs.writeFileSync(path.join(out, `tests_${scale}x.png`), Buffer.from(shot.data, 'base64'));
  await evaluate(`document.getElementById('timbre-strip').scrollIntoView({block: 'center'})`);
  await sleep(300);
  const strip = await call('Page.captureScreenshot', {format: 'png'});
  fs.writeFileSync(path.join(out, `strip_${scale}x.png`), Buffer.from(strip.data, 'base64'));
}
console.log('problems:', problems.length ? problems : 'none');
edge.kill();
server.close();
process.exit(0);
