// Clicks through the real page in headless Chromium: picks the game folder, builds, downloads the zip.
//   node tools/web/ui-test.mjs <game folder> <work/site-dist> <download folder> [<your own Lossless.dll>]
// With a Lossless.dll it is picked too, after a wrong file, and must be in everything that is saved.
import { spawn } from 'node:child_process';
import { mkdtempSync, readFileSync, readdirSync } from 'node:fs';
import { join } from 'node:path';
import { tmpdir } from 'node:os';

const [game, dist, downloads, lossless] = process.argv.slice(2);
const here = new URL('.', import.meta.url).pathname;
const server = spawn('node', [join(here, 'serve.mjs'), dist, '8124'], { stdio: 'ignore' });
const profile = mkdtempSync(join(tmpdir(), 'chromium-'));
const chrome = spawn('chromium', ['--headless=new', '--remote-debugging-port=9334', `--user-data-dir=${profile}`, '--no-first-run',
  '--mute-audio', 'about:blank'], { stdio: 'ignore' });
const stop = (code) => { chrome.kill(); server.kill(); process.exit(code); };
let targets;
for (let i = 0; i < 50 && !targets; i++) { await new Promise((r) => setTimeout(r, 200)); try { targets = await (await fetch('http://127.0.0.1:9334/json/list')).json(); } catch {} }
const ws = new WebSocket(targets.find((t) => t.type === 'page').webSocketDebuggerUrl);
await new Promise((r) => ws.addEventListener('open', r));
let id = 0; const waiting = new Map();
const send = (method, params = {}) => new Promise((resolve) => { const i = ++id; waiting.set(i, resolve); ws.send(JSON.stringify({ id: i, method, params })); });
ws.addEventListener('message', (e) => {
  const m = JSON.parse(e.data);
  if (m.id && waiting.has(m.id)) { if (m.error) console.log('CDP error', m.error.message); waiting.get(m.id)(m.result); waiting.delete(m.id); }
  if (m.method === 'Runtime.exceptionThrown') console.log('[page exception]', m.params.exceptionDetails.exception?.description);
  if (m.method === 'Runtime.consoleAPICalled') console.log('[page]', m.params.args.map((a) => a.value ?? a.description).join(' '));
});
// The browser's memory, all its processes together
const memory = () => {
  let total = 0;
  for (const p of readdirSync('/proc').filter((n) => /^\d+$/.test(n))) {
    try {
      if (readFileSync(`/proc/${p}/cmdline`, 'utf8').includes(profile)) total += Number(/^Pss:\s+(\d+)/m.exec(readFileSync(`/proc/${p}/smaps_rollup`, 'utf8'))?.[1] ?? 0);
    } catch { /* gone, or not ours to read */ }
  }
  return total / 1e6;
};
let peak = 0;
const evaluate = async (expression) => (await send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true })).result.value;
const waitFor = async (expression, what, seconds = 3600) => {
  for (let i = 0; i < seconds; i++) { if (await evaluate(expression)) return; await new Promise((r) => setTimeout(r, 1000)); }
  console.log('TIMEOUT waiting for', what); stop(1);
};
await send('Runtime.enable');
await send('DOM.enable');
await send('Page.enable');
await send('Browser.setDownloadBehavior', { behavior: 'allow', downloadPath: downloads });
await send('Page.navigate', { url: 'http://127.0.0.1:8124/?test' });
await waitFor(`document.readyState === 'complete' && !!document.querySelector('#pick')`, 'the page');
const doc = await send('DOM.getDocument');
const input = await send('DOM.querySelector', { nodeId: doc.root.nodeId, selector: '#pick' });
await send('DOM.setFileInputFiles', { nodeId: input.nodeId, files: [game] });
console.log('picked:', await evaluate(`document.querySelector('#pick').files.length + ' files, first ' + document.querySelector('#pick').files[0]?.webkitRelativePath`));
await waitFor(`!document.querySelector('#s1 .found').hidden || !document.querySelector('#s1 .problem').hidden`, 'the check', 120);
console.log('step 1:', await evaluate(`document.querySelector('#s1 .found').hidden ? 'PROBLEM ' + document.querySelector('#s1 .problem').textContent : document.querySelector('#s1 .found').textContent.trim()`));
const lsfgState = () => evaluate(`['.row','.found','.after','.wrong'].map(s => s + (document.querySelector('#lsfg ' + s).hidden ? '-' : '+')).join(' ')`);
if (lossless) {
  const field = await send('DOM.querySelector', { nodeId: doc.root.nodeId, selector: '#lsfg-pick' });
  const pickLossless = async (file, want, what) => {
    await send('DOM.setFileInputFiles', { nodeId: field.nodeId, files: [file] });
    await new Promise((r) => setTimeout(r, 1500));
    const got = await lsfgState();
    console.log(`frame generation, ${what}: ${got}`);
    if (got !== want) { console.log('WRONG, not', want); stop(1); }
  };
  const taken = '.row- .found+ .after+ .wrong-';
  await pickLossless(join(dist, 'index.html'), '.row+ .found- .after- .wrong+', 'a wrong file');
  await pickLossless(lossless, taken, 'the right one');
  await evaluate(`document.querySelector('#lsfg-remove').click()`);
  console.log('frame generation, removed:', await lsfgState());
  await pickLossless(lossless, taken, 'again');
}
await evaluate(`document.querySelector('#start').click()`);
const t0 = Date.now();
let last = '';
for (;;) {
  const state = await evaluate(`JSON.stringify({ done: !document.querySelector('#s2 .done').hidden, problem: document.querySelector('#s2 .problem').hidden ? '' : document.querySelector('#s2 .problem').textContent, tasks: [...document.querySelectorAll('#tasks li')].map(l => l.textContent.trim()).join(' | '), eta: document.querySelector('#eta').textContent })`);
  const s = JSON.parse(state);
  peak = Math.max(peak, memory());
  const line = `${s.tasks} -- ${s.eta} -- ${memory().toFixed(1)} GB`;
  if (line !== last && (Date.now() - t0) % 60000 < 5000) { console.log(`${Math.round((Date.now() - t0) / 1000)} s: ${line}`); last = line; }
  if (s.problem) { console.log('BUILD PROBLEM', s.problem); stop(1); }
  if (s.done) break;
  await new Promise((r) => setTimeout(r, 3000));
}
console.log(`built in ${Math.round((Date.now() - t0) / 1000)} s, at most ${peak.toFixed(1)} GB of memory`);
console.log('step 2:', await evaluate(`document.querySelector('#s2 .done').textContent.replace(/\\s+/g, ' ').trim()`));
console.log('save buttons:', await evaluate(`['#save-folder','#save-zip','#save-port'].map(s => s + (document.querySelector(s).closest('[hidden]') ? ' hidden' : ' shown')).join(', ')`));
await evaluate(`document.querySelector('#save-zip').click()`);
await waitFor(`/downloads|stopped/.test(document.querySelector('#save-status').textContent)`, 'the zip', 1200);
console.log('step 3:', await evaluate(`document.querySelector('#save-status').textContent`));
for (let i = 0; i < 120; i++) { if (readdirSync(downloads).some((f) => f.endsWith('.zip'))) break; await new Promise((r) => setTimeout(r, 1000)); }
await new Promise((r) => setTimeout(r, 5000));
console.log('downloaded:', readdirSync(downloads).join(', '));
await evaluate(`document.querySelector('#save-port').click()`);
for (let i = 0; i < 60; i++) { if (readdirSync(downloads).some((f) => f.endsWith('-update.zip'))) break; await new Promise((r) => setTimeout(r, 1000)); }
await new Promise((r) => setTimeout(r, 3000));
console.log('with the update:', readdirSync(downloads).join(', '));
// Saving to a folder: the same code, into the browser's private storage (the SD card's picker can't be clicked headless)
await send('Storage.overrideQuotaForOrigin', { origin: 'http://127.0.0.1:8124', quotaSize: 4e9 });
console.log('saved to a folder:', await evaluate(`(async () => {
  const root = await navigator.storage.getDirectory();
  await window.__saveTo(root);
  const walk = async (d) => { let n = 0, size = 0; for await (const [, h] of d.entries()) { if (h.kind === 'file') { n++; size += (await h.getFile()).size; } else { const r = await walk(h); n += r.n; size += r.size; } } return { n, size }; };
  const home = await (await root.getDirectoryHandle('switch')).getDirectoryHandle('naughty-bear');
  const sha = async (name) => [...new Uint8Array(await crypto.subtle.digest('SHA-256', await (await (await home.getFileHandle(name)).getFile()).arrayBuffer()))].map((b) => b.toString(16).padStart(2, '0')).join('');
  return JSON.stringify({ status: document.querySelector('#save-status').textContent, ...(await walk(home)), nro: await sha('naughty-bear.nro'), shaders: await sha('deko3d_glsl.bin'), cache: await sha('deko3d_shaders.bin'),
    lossless: await home.getDirectoryHandle('lsfg').then(async (d) => (await (await d.getFileHandle('Lossless.dll')).getFile()).size, () => 'none') });
})()`));
stop(0);
