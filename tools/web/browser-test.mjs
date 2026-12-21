// Runs the page's build in headless Chromium: node tools/web/browser-test.mjs <game folder> <work/site-dist> [workers]
// Starts the local server, opens browser-test.html, follows its log over the DevTools protocol, prints the result.
import { spawn } from 'node:child_process';
import { copyFileSync, readdirSync, statSync, writeFileSync, mkdtempSync, readFileSync } from 'node:fs';
import { join } from 'node:path';
import { tmpdir } from 'node:os';

const [game, dist, workers = '4'] = process.argv.slice(2);
const here = new URL('.', import.meta.url).pathname;
copyFileSync(join(here, 'browser-test.html'), join(dist, 'browser-test.html'));
const list = [];
const walk = (rel) => { for (const n of readdirSync(join(game, rel))) { const r = rel ? `${rel}/${n}` : n; const s = statSync(join(game, r)); if (s.isDirectory()) walk(r); else list.push({ path: r, size: s.size }); } };
walk('');
writeFileSync(join(dist, 'god-list.json'), JSON.stringify(list));
const server = spawn('node', [join(here, 'serve.mjs'), dist, '8123', `/god=${game}`], { stdio: 'ignore' });
const profile = mkdtempSync(join(tmpdir(), 'chromium-'));
const chrome = spawn('chromium', ['--headless=new', '--remote-debugging-port=9333', `--user-data-dir=${profile}`, '--no-first-run',
  '--mute-audio', 'about:blank'], { stdio: 'ignore' });
const stop = (code) => { chrome.kill(); server.kill(); process.exit(code); };
let version;
for (let i = 0; i < 50 && !version; i++) { await new Promise((r) => setTimeout(r, 200)); try { version = await (await fetch('http://127.0.0.1:9333/json/list')).json(); } catch {} }
const page = version.find((t) => t.type === 'page');
const ws = new WebSocket(page.webSocketDebuggerUrl);
await new Promise((r) => ws.addEventListener('open', r));
let id = 0; const waiting = new Map();
const send = (method, params = {}) => new Promise((resolve) => { const i = ++id; waiting.set(i, resolve); ws.send(JSON.stringify({ id: i, method, params })); });
ws.addEventListener('message', (e) => {
  const m = JSON.parse(e.data);
  if (m.id && waiting.has(m.id)) { waiting.get(m.id)(m.result); waiting.delete(m.id); }
  if (m.method === 'Runtime.consoleAPICalled') console.log('[page]', m.params.args.map((a) => a.value ?? a.description).join(' '));
  if (m.method === 'Runtime.exceptionThrown') console.log('[page exception]', JSON.stringify(m.params.exceptionDetails).slice(0, 500));
});
await send('Runtime.enable');
await send('Page.navigate', { url: `http://127.0.0.1:8123/browser-test.html?workers=${workers}` });
const rss = () => { let t = 0; for (const p of readdirSync('/proc')) { if (!/^\d+$/.test(p)) continue; try { if (!readFileSync(`/proc/${p}/cmdline`, 'utf8').includes(profile)) continue; const m = /VmRSS:\s+(\d+)/.exec(readFileSync(`/proc/${p}/status`, 'utf8')); if (m) t += Number(m[1]); } catch {} } return t / 1e6; };
let peak = 0;
for (;;) {
  await new Promise((r) => setTimeout(r, 2000));
  peak = Math.max(peak, rss());
  const r = await send('Runtime.evaluate', { expression: 'JSON.stringify(window.__result || null)', returnByValue: true });
  const v = JSON.parse(r.result.value);
  if (v) { console.log('RESULT', JSON.stringify(v), `browser memory peak ${peak.toFixed(1)} GB`); stop(v.error ? 1 : 0); }
}
