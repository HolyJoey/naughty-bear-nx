// The page's build in headless Firefox over WebDriver BiDi: node tools/web/firefox-test.mjs <game folder> <work/site-dist> [workers]
// Set TMPDIR to a folder on disk: the browser profile goes there.
import { spawn } from 'node:child_process';
import { copyFileSync, readdirSync, statSync, writeFileSync, mkdtempSync } from 'node:fs';
import { join } from 'node:path';
import { tmpdir } from 'node:os';

const [game, dist, workers = '4'] = process.argv.slice(2);
const here = new URL('.', import.meta.url).pathname;
copyFileSync(join(here, 'browser-test.html'), join(dist, 'browser-test.html'));
const list = [];
const walk = (rel) => { for (const n of readdirSync(join(game, rel))) { const r = rel ? `${rel}/${n}` : n; const s = statSync(join(game, r)); if (s.isDirectory()) walk(r); else list.push({ path: r, size: s.size }); } };
walk('');
writeFileSync(join(dist, 'god-list.json'), JSON.stringify(list));
const server = spawn('node', [join(here, 'serve.mjs'), dist, '8125', `/god=${game}`], { stdio: 'ignore' });
const profile = mkdtempSync(join(tmpdir(), 'firefox-'));
const firefox = spawn('firefox', ['--headless', '--remote-debugging-port', '9335', '--profile', profile, '--no-remote'],
  { stdio: 'ignore', env: { ...process.env, MOZ_HEADLESS: '1' } });
const stop = (code) => { firefox.kill(); server.kill(); process.exit(code); };
let ws;
for (let i = 0; i < 100 && !ws; i++) {
  await new Promise((r) => setTimeout(r, 300));
  try { const s = new WebSocket('ws://127.0.0.1:9335/session'); await new Promise((res, rej) => { s.onopen = res; s.onerror = rej; }); ws = s; } catch {}
}
if (!ws) { console.log('no Firefox remote'); stop(1); }
let id = 0; const waiting = new Map();
ws.onmessage = (e) => {
  const m = JSON.parse(e.data);
  if (m.id && waiting.has(m.id)) { waiting.get(m.id)(m); waiting.delete(m.id); }
  if (m.method === 'log.entryAdded') console.log('[page]', m.params.text);
};
const send = (method, params = {}) => new Promise((resolve) => { const i = ++id; waiting.set(i, resolve); ws.send(JSON.stringify({ id: i, method, params })); });
const session = await send('session.new', { capabilities: {} });
console.log('Firefox', session.result?.capabilities?.browserVersion ?? JSON.stringify(session.error ?? session));
await send('session.subscribe', { events: ['log.entryAdded'] });
const tree = await send('browsingContext.getTree', {});
const context = tree.result.contexts[0].context;
await send('browsingContext.navigate', { context, url: `http://127.0.0.1:8125/browser-test.html?workers=${workers}`, wait: 'complete' });
for (;;) {
  await new Promise((r) => setTimeout(r, 3000));
  const r = await send('script.evaluate', { expression: 'JSON.stringify(window.__result || null)', target: { context }, awaitPromise: false });
  const v = r.result?.result?.value ? JSON.parse(r.result.result.value) : null;
  if (v) { console.log('RESULT', JSON.stringify(v)); stop(v.error ? 1 : 0); }
}
