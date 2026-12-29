// The builder page: pick the game, build, save. Everything runs here; nothing is uploaded.
import { findGame, loadTools, buildAll, sha256, KNOWN, BuildError } from './build.mjs';
import { ZipWriter } from './zip.mjs';
import { isLossless, MAX_BYTES } from './lsfg.mjs';

const $ = (s) => document.querySelector(s);
const show = (sel, on = true) => document.querySelectorAll(sel).forEach((el) => { el.hidden = !on; });
const mb = (n) => (n >= 1e9 ? `${(n / 1e9).toFixed(1)} GB` : `${Math.round(n / 1e6)} MB`);
const minutes = (ms) => { const m = Math.round(ms / 60000); return m <= 1 ? 'a minute' : `${m} minutes`; };
const ASSETS = new URL('./assets/', import.meta.url);

let game = null, built = null;

// Closing the tab throws the build away: the browser asks first while there is one that isn't saved yet
let unsaved = false;
window.addEventListener('beforeunload', (e) => { if (unsaved) e.preventDefault(); });

function setStep(n) {
  ['#s1', '#s2', '#s3'].forEach((id, i) => {
    const el = $(id);
    el.classList.toggle('active', i === n);
    el.classList.toggle('finished', i < n);
    el.classList.toggle('locked', i > n);
  });
}

function problem(where, text, details) {
  const box = $(`${where} .problem`);
  box.hidden = false;
  box.querySelector('.text').textContent = text;
  const d = box.querySelector('details');
  d.hidden = !details;
  if (details) d.querySelector('pre').textContent = details;
}

// ---------------------------------------------------------------- 1. the game
const fileOf = (file, path) => ({ path, size: file.size, read: async (o, l) => new Uint8Array(await file.slice(o, o + l).arrayBuffer()) });

async function entriesFromDrop(items) {
  const out = [];
  const walk = async (entry, prefix) => {
    if (entry.isFile) {
      const file = await new Promise((res, rej) => entry.file(res, rej));
      out.push(fileOf(file, prefix + entry.name));
    } else if (entry.isDirectory) {
      const reader = entry.createReader();
      for (;;) {
        const batch = await new Promise((res, rej) => reader.readEntries(res, rej));
        if (!batch.length) break;
        for (const e of batch) await walk(e, `${prefix}${entry.name}/`);
      }
    }
  };
  for (const item of items) {
    const entry = item.webkitGetAsEntry?.();
    if (entry) await walk(entry, '');
  }
  return out;
}

async function pick(files) {
  $('#s1 .problem').hidden = true;
  show('#s1 .drop', false);
  show('#s1 .looking');
  try {
    game = await findGame(files);
    const digest = await sha256(game.xex);
    const size = game.entries.reduce((n, e) => n + (e.size || 0), 0);
    show('#s1 .looking', false);
    $('#found-kind').textContent = `${{ god: 'Games on Demand package', iso: 'Disc image' }[game.kind] ?? 'Game folder'}, ${mb(size)}`;
    if (KNOWN[digest]) {
      $('#found-name').textContent = 'Naughty Bear: Gold Edition';
      $('#found-check').textContent = 'the version the port is made for';
      show('#s1 .found');
      setStep(1);
    } else {
      show('#s1 .drop');
      problem('#s1', `This copy's default.xex isn't the one the port is made for (sha256 ${digest}). The port is made for ` +
        'one exact version of the game: Naughty Bear: Gold Edition from Games on Demand. Another version can\'t be built.');
    }
  } catch (e) {
    show('#s1 .looking', false);
    show('#s1 .drop');
    problem('#s1', e instanceof BuildError || e.name === 'GoDError' ? e.message : `Could not read that: ${e.message}`);
  }
}

const input = $('#pick');
$('#s1 .drop').onclick = () => input.click();
$('#s1 .drop').onkeydown = (e) => { if (e.key === 'Enter' || e.key === ' ') input.click(); };
input.onchange = () => pick([...input.files].map((f) => fileOf(f, f.webkitRelativePath || f.name)));
const drop = $('#s1 .drop');
drop.ondragover = (e) => { e.preventDefault(); drop.classList.add('over'); };
drop.ondragleave = () => drop.classList.remove('over');
drop.ondrop = async (e) => {
  e.preventDefault();
  drop.classList.remove('over');
  pick(await entriesFromDrop([...e.dataTransfer.items]));
};

// Frame generation, for who wants it: the player's own Lossless.dll, put on the card with the game
let lossless = null;
function showLossless(wrong = false) {
  show('#lsfg .row', !lossless);
  show('#lsfg .found, #lsfg .after', !!lossless);
  show('#lsfg .wrong', wrong);
}
$('#lsfg-button').onclick = () => $('#lsfg-pick').click();
$('#lsfg-pick').onchange = async (e) => {
  const file = e.target.files[0];
  if (!file) return;
  const bytes = file.size <= MAX_BYTES ? new Uint8Array(await file.arrayBuffer()) : new Uint8Array(0);
  e.target.value = ''; // so the same file can be picked again
  lossless = isLossless(bytes) ? bytes : null;
  showLossless(!lossless);
};
$('#lsfg-remove').onclick = () => { lossless = null; showLossless(); };

// ---------------------------------------------------------------- 2. the build
function workerCount() {
  const cores = navigator.hardwareConcurrency || 4;
  const memory = navigator.deviceMemory || 8; // GB, rounded down by the browser, at most 8
  return Math.max(1, Math.min(cores - 1, Math.floor(memory / 1.25), 8));
}

function task(name, state, note = '') {
  const li = $(`#tasks [data-task="${name}"]`);
  li.querySelector('.state').className = `state ${state}`;
  li.querySelector('.note').textContent = note;
}

// The shader translator: its modules here, and one worker of it (it says when its tools are loaded)
async function loadShaderTools() {
  const file = async (name) => {
    const r = await fetch(new URL(`./shaders/release/${name}`, import.meta.url));
    if (!r.ok) throw new BuildError(`Could not download ${name} (${r.status}).`);
    return r;
  };
  const [build, pool, forms, translator, common, variants] = await Promise.all([import('./shaders/lib/build.js'), import('./shaders/lib/pool.js'),
    import('./shaders/lib/variants.js'), import('./shaders/wasm/renut_hlsl.mjs'),
    file('shader_common.h').then((x) => x.arrayBuffer()), file('variants.txt').then((x) => x.text())]);
  return { ...build, ...pool, ...forms, createTranslator: translator.default, common: new Uint8Array(common), variants };
}
function shaderToolWorker(w) {
  return new Promise((resolve, reject) => {
    w.onerror = (e) => reject(new BuildError(`The shader translator could not start: ${e.message}`));
    w.onmessage = () => {
      w.onmessage = null;
      resolve({ post: (m, t) => w.postMessage(m, t), onMessage: (f) => w.addEventListener('message', (e) => f(e.data)), terminate: () => w.terminate() });
    };
  });
}

const makeShaderWorker = () => shaderToolWorker(new Worker(new URL('./shaders/glsl_worker.js', import.meta.url), { type: 'module' }));
const makeUamWorker = () => shaderToolWorker(new Worker(new URL('./shaders/uam_worker.js', import.meta.url), { type: 'module' }));

$('#start').onclick = async () => {
  show('#s2 [data-before]', false);
  show('#s2 .running');
  $('#s2 .problem').hidden = true;
  const started = Date.now();
  unsaved = true;
  let wake = null;
  try { wake = await navigator.wakeLock?.request('screen'); } catch { /* not allowed: fine */ }
  const bar = $('#s2 .bar i');
  const setBar = (f) => { bar.style.width = `${Math.round(f * 100)}%`; $('#s2 .bar').setAttribute('aria-valuenow', Math.round(f * 100)); };
  // Rough shares of the time: download 5%, recompile 7%, compile 70%, link 1%, shaders 7%, compiling them 10%
  let compileStart = 0;
  try {
    task('tools', 'now');
    const tools = await loadTools(async (name) => {
      const r = await fetch(new URL(name, ASSETS));
      if (!r.ok) throw new BuildError(`Could not download ${name} (${r.status}).`);
      return r.body;
    }, (f) => { setBar(0.05 * f); task('tools', 'now', `${Math.round(f * 100)}%`); });
    task('tools', 'ok', 'done');
    const workers = workerCount();
    built = await buildAll(game, tools, {
      workers, makeShaderWorker, makeUamWorker, shaderTools: await loadShaderTools(),
      makeWorker: () => new Worker(new URL('./worker.mjs', import.meta.url), { type: 'module' }),
      onStep: (step, done, total) => {
        if (step === 'recompile') {
          task('recompile', done ? 'ok' : 'now', done ? 'done' : '');
          setBar(done ? 0.12 : 0.06);
        } else if (step === 'compile') {
          if (!compileStart) compileStart = Date.now();
          task('compile', done === total && total > 1 ? 'ok' : 'now', total > 1 ? `${done} of ${total}` : 'starting');
          if (total > 1) {
            setBar(0.12 + 0.7 * (done / total));
            if (done > 4) {
              const left = ((Date.now() - compileStart) / done) * (total - done);
              $('#eta').textContent = `About ${minutes(left + 360000)} left. Keep this tab open.`;
            }
          }
        } else if (step === 'link') {
          task('link', done ? 'ok' : 'now', done ? 'done' : '');
          setBar(done ? 0.83 : 0.82);
          $('#eta').textContent = 'A few minutes left. Keep this tab open.';
        } else if (step === 'find shaders' || step === 'shaders') {
          const finding = step === 'find shaders';
          task('shaders', !finding && done === total ? 'ok' : 'now', finding ? 'looking for them' : `${done} of ${total}`);
          setBar(finding ? 0.83 + 0.01 * (done / total) : 0.84 + 0.06 * (done / total));
        } else if (step === 'shader cache') {
          task('cache', done === total ? 'ok' : 'now', `${done} of ${total}`);
          setBar(0.9 + 0.1 * (done / total));
        }
      },
    });
    show('#s2 .running', false);
    $('#built-time').textContent = `Built in ${minutes(Date.now() - started)}`;
    $('#built-sha').textContent = built.sha256;
    show('#s2 .done');
    setStep(2);
  } catch (e) {
    console.error(e);
    unsaved = false;
    problem('#s2', e instanceof BuildError ? e.message.split('\n')[0] : `The build stopped: ${e.message}`,
      e instanceof BuildError ? e.message : e.stack);
    show('#s2 [data-before]');
  } finally {
    wake?.release?.();
  }
};

// ---------------------------------------------------------------- 3. saving
// The files for the SD card, in switch/naughty-bear/: the port's (the program, the shaders and those compiled), the player's
// Lossless.dll if there is one, and the game's in game/
const portFiles = () => [['naughty-bear.nro', built.nro], ['deko3d_glsl.bin', built.shaders], ['deko3d_shaders.bin', built.cache],
  ...(lossless ? [['lsfg/Lossless.dll', lossless]] : [])];
function* gameFiles() {
  for (const e of game.entries) {
    if (e.path.split('/')[0] === '$SystemUpdate') continue; // an Xbox system update: the port has no use for it
    yield e;
  }
}

async function saveToFolder() {
  let root;
  try {
    root = await window.showDirectoryPicker({ id: 'sdcard', mode: 'readwrite' });
  } catch { return; }
  await saveTo(root);
}

async function saveTo(root) {
  const status = $('#save-status');
  try {
    const dir = async (base, path) => {
      let d = base;
      for (const p of path.split('/').filter(Boolean)) d = await d.getDirectoryHandle(p, { create: true });
      return d;
    };
    const write = async (folder, name, chunks) => {
      const w = await (await folder.getFileHandle(name, { create: true })).createWritable();
      for await (const c of chunks instanceof Uint8Array ? [chunks] : chunks) await w.write(c);
      await w.close();
    };
    const home = await dir(root, 'switch/naughty-bear');
    for (const [name, bytes] of portFiles()) {
      const parts = name.split('/');
      await write(await dir(home, parts.slice(0, -1).join('/')), parts.at(-1), bytes);
    }
    const files = [...gameFiles()];
    const total = files.reduce((n, e) => n + (e.size || 0), 0);
    let done = 0;
    for (const e of files) {
      const parts = e.path.split('/');
      const folder = await dir(home, ['game', ...parts.slice(0, -1)].join('/'));
      if (e.directory) { await dir(home, `game/${e.path}`); continue; }
      await write(folder, parts.at(-1), (async function* () {
        for await (const c of game.readFile(e)) { done += c.length; status.textContent = `Saving: ${Math.round((done / total) * 100)}%`; yield c; }
      })());
    }
    unsaved = false;
    status.textContent = `Saved in ${root.name}/switch/naughty-bear.`;
  } catch (e) {
    status.textContent = `Saving stopped: ${e.message}`;
  }
}

// The zips hold the naughty-bear folder, to be unzipped into the card's switch folder
async function saveZip() {
  const status = $('#save-status');
  const zip = new ZipWriter();
  try {
    for (const [name, bytes] of portFiles()) await zip.add(`naughty-bear/${name}`, bytes);
    const files = [...gameFiles()];
    const total = files.reduce((n, e) => n + (e.size || 0), 0);
    let done = 0;
    for (const e of files) {
      if (e.directory) { await zip.add(`naughty-bear/game/${e.path}/`, new Uint8Array(0)); continue; }
      await zip.add(`naughty-bear/game/${e.path}`, (async function* () {
        for await (const c of game.readFile(e)) { done += c.length; status.textContent = `Making the zip: ${Math.round((done / total) * 100)}%`; yield c; }
      })());
    }
    const url = URL.createObjectURL(zip.finish());
    const a = document.createElement('a');
    a.href = url;
    a.download = 'naughty-bear.zip';
    a.click();
    unsaved = false;
    status.textContent = 'naughty-bear.zip is in your downloads.';
  } catch (e) {
    status.textContent = `The zip stopped: ${e.message}`;
  }
}

// A browser that can't write to a folder: the zip is the way
if (!window.showDirectoryPicker) {
  $('#folder-way').hidden = true;
  $('#save-zip').classList.remove('small');
}
$('#save-folder').onclick = saveToFolder;
$('#save-zip').onclick = saveZip;
$('#save-port').onclick = async () => {
  const zip = new ZipWriter();
  for (const [name, bytes] of portFiles()) await zip.add(`naughty-bear/${name}`, bytes);
  const a = document.createElement('a');
  a.href = URL.createObjectURL(zip.finish());
  a.download = 'naughty-bear-update.zip';
  a.click();
  unsaved = false;
};

// For tools/web/ui-test.mjs: the same saving into the browser's own storage, which no picker can reach headless
if (new URLSearchParams(location.search).has('test')) Object.assign(window, { __saveTo: saveTo, __built: (b) => { built = b; } });

setStep(0);
