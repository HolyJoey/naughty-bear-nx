// The page in headless Firefox (WebDriver BiDi, no driver needed): takes a disc image, builds, and prints the files' sha256.
//   node tools/web/firefox-test.mjs <folder with the image> <image's name> <work/site-dist> [check]     check: stop after step 1
// Firefox can't be given a folder from outside, so the page gets the image as if it was picked.
import { spawn } from 'node:child_process';
import { mkdtempSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { tmpdir } from 'node:os';

const [folder, image, dist, only] = process.argv.slice(2);
const here = new URL('.', import.meta.url).pathname;
const server = spawn('node', [join(here, 'serve.mjs'), dist, '8125', `/iso=${resolve(folder)}`], { stdio: 'ignore' });
const profile = mkdtempSync(join(tmpdir(), 'firefox-'));
const firefox = spawn('firefox', ['--headless', '--no-remote', '--profile', profile, '--remote-debugging-port', '9335'], { stdio: 'ignore' });
const stop = (code) => { firefox.kill(); server.kill(); setTimeout(() => process.exit(code), 1500); };
let ws;
for (let i = 0; i < 60 && !ws; i++) {
  await new Promise((r) => setTimeout(r, 500));
  ws = await new Promise((r) => { const w = new WebSocket('ws://127.0.0.1:9335/session'); w.onopen = () => r(w); w.onerror = () => r(null); });
}
if (!ws) { console.log('Firefox did not answer'); stop(1); }
let id = 0; const waiting = new Map();
const send = (method, params = {}) => new Promise((res, rej) => { const i = ++id; waiting.set(i, [res, rej]); ws.send(JSON.stringify({ id: i, method, params })); });
ws.onmessage = (e) => {
  const m = JSON.parse(e.data);
  if (waiting.has(m.id)) { const [res, rej] = waiting.get(m.id); waiting.delete(m.id); if (m.type === 'error') rej(new Error(`${m.error}: ${m.message}`)); else res(m.result); }
  if (m.method === 'log.entryAdded' && m.params.level === 'error') console.log('[page error]', m.params.text);
};
await send('session.new', { capabilities: {} });
await send('session.subscribe', { events: ['log.entryAdded'] });
const context = (await send('browsingContext.getTree')).contexts[0].context;
await send('browsingContext.navigate', { context, url: 'http://127.0.0.1:8125/?test', wait: 'complete' });
const evaluate = async (expression) => {
  const r = await send('script.evaluate', { expression, target: { context }, awaitPromise: true });
  if (r.type === 'exception') throw new Error(r.exceptionDetails.text);
  return r.result.value;
};
const text = (selector) => evaluate(`document.querySelector('${selector}').textContent.replace(/\\s+/g, ' ').trim()`);
console.log('browser:', await evaluate('navigator.userAgent'));
await evaluate(`(async () => {
  const file = new File([await (await fetch('/iso/${image}')).blob()], '${image}');
  Object.defineProperty(file, 'webkitRelativePath', { value: 'game/${image}' });
  const input = document.querySelector('#pick');
  Object.defineProperty(input, 'files', { value: [file] });
  input.dispatchEvent(new Event('change'));
})()`);
for (let i = 0; i < 180 && await evaluate(`document.querySelector('#s1 .found').hidden && document.querySelector('#s1 .problem').hidden`); i++) await new Promise((r) => setTimeout(r, 1000));
console.log('step 1:', await evaluate(`document.querySelector('#s1 .found').hidden`) ? `PROBLEM ${await text('#s1 .problem')}` : await text('#s1 .found'));
if (only === 'check' || await evaluate(`document.querySelector('#s1 .found').hidden`)) stop(0);
else {
  await evaluate(`document.querySelector('#start').click()`);
  const t0 = Date.now(); let minute = -1;
  for (;;) {
    await new Promise((r) => setTimeout(r, 3000));
    const s = Math.round((Date.now() - t0) / 1000);
    if (Math.floor(s / 60) !== minute) { minute = Math.floor(s / 60); console.log(`${s} s:`, await evaluate(`[...document.querySelectorAll('#tasks li')].map((l) => l.textContent.trim()).join(' | ')`)); }
    if (!await evaluate(`document.querySelector('#s2 .problem').hidden`)) { console.log('BUILD PROBLEM', await text('#s2 .problem')); stop(1); break; }
    if (await evaluate(`!document.querySelector('#s2 .done').hidden`)) {
      console.log(`built in ${s} s`); console.log('step 2:', await text('#s2 .done'));
      console.log('save buttons:', await evaluate(`['#save-folder','#save-zip','#save-port'].map((s) => s + (document.querySelector(s).closest('[hidden]') ? ' hidden' : ' shown')).join(', ')`));
      // Saving, into the browser's private storage
      console.log('saved to a folder:', await evaluate(`(async () => {
        const root = await navigator.storage.getDirectory();
        await window.__saveTo(root);
        const home = await (await root.getDirectoryHandle('switch')).getDirectoryHandle('naughty-bear');
        const walk = async (d) => { let n = 0; for await (const [, h] of d.entries()) n += h.kind === 'file' ? 1 : await walk(h); return n; };
        const sha = async (name) => [...new Uint8Array(await crypto.subtle.digest('SHA-256', await (await (await home.getFileHandle(name)).getFile()).arrayBuffer()))].map((b) => b.toString(16).padStart(2, '0')).join('');
        return JSON.stringify({ status: document.querySelector('#save-status').textContent, n: await walk(home), nro: await sha('naughty-bear.nro'), shaders: await sha('deko3d_glsl.bin'), cache: await sha('deko3d_shaders.bin') });
      })()`));
      stop(0); break;
    }
  }
}
