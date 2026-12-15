// The builder in the page: the steps of tools/builder/build_pack.py, in Web Workers, with the files in memory.
//
//   const game = await findGame(files)              // files: [{ path, size, read(offset, length) }] from a folder
//   const tools = await loadTools(getAsset, onProgress)
//   const result = await buildNro(game, tools, { workers, log, onStep })
//     -> { nro, sha256, icon, entries: the game files to copy }

import { openGoD } from './god.mjs';
import { iconFromNxeart } from './icon.mjs';
import { makeNacp, elfToNro } from './nro.mjs';

// The copies the port is made for: sha256 of default.xex
export const KNOWN = {
  '3ad6b6af31488336e70a7b2846185c5f49b0ff9e22196363a2bdf3049cdb73a9': 'Naughty Bear: Gold Edition (Games on Demand, 464F07D8)',
};

export class BuildError extends Error {}

const hex = (buf) => [...new Uint8Array(buf)].map((b) => b.toString(16).padStart(2, '0')).join('');
export const sha256 = async (bytes) => hex(await crypto.subtle.digest('SHA-256', bytes));

async function readAll(entry, read) {
  const out = new Uint8Array(entry.size);
  let at = 0;
  for await (const chunk of read(entry)) { out.set(chunk, at); at += chunk.length; }
  return out;
}

/**
 * The game in the files of a chosen folder: a Games on Demand package (a header file and its .data folder), or
 * files already unpacked (Default.xex at the top). Returns { kind, entries, readFile, xex, nxeart }.
 */
export async function findGame(files) {
  const lower = (p) => p.toLowerCase();
  // Unpacked: the folder holding default.xex, the shallowest one
  const xexes = files.filter((f) => lower(f.path).split('/').at(-1) === 'default.xex')
    .sort((a, b) => a.path.split('/').length - b.path.split('/').length);
  // A package: a file next to a folder of the same name plus .data
  for (const f of files) {
    const dataPrefix = `${f.path}.data/`;
    const data = files.filter((g) => g.path.startsWith(dataPrefix) && /^Data\d{4}$/.test(g.path.slice(dataPrefix.length)))
      .sort((a, b) => (a.path < b.path ? -1 : 1));
    if (!data.length || f.size > 1 << 20) continue;
    const header = await f.read(0, f.size);
    const god = await openGoD(header, data);
    const find = (name) => god.entries.find((e) => !e.directory && lower(e.path) === name);
    const xexEntry = find('default.xex');
    if (!xexEntry) throw new BuildError('The package has no default.xex.');
    const nxeartEntry = find('nxeart');
    return {
      kind: 'god', titleId: god.titleId,
      entries: god.entries, readFile: god.readFile,
      xex: await readAll(xexEntry, god.readFile),
      nxeart: nxeartEntry ? await readAll(nxeartEntry, god.readFile) : null,
    };
  }
  if (xexes.length) {
    const top = xexes[0].path.slice(0, -'default.xex'.length);
    const inside = files.filter((f) => f.path.startsWith(top));
    const entries = inside.map((f) => ({ path: f.path.slice(top.length), size: f.size, directory: false, file: f }));
    const readFile = async function* (entry) {
      for (let at = 0; at < entry.size; at += 8 << 20) yield await entry.file.read(at, Math.min(8 << 20, entry.size - at));
    };
    const nx = entries.find((e) => lower(e.path) === 'nxeart');
    return {
      kind: 'folder', entries, readFile,
      xex: await xexes[0].read(0, xexes[0].size),
      nxeart: nx ? await nx.file.read(0, nx.size) : null,
    };
  }
  throw new BuildError('No game found in this folder: no Games on Demand package and no default.xex.');
}

/** Unpacks a ustar archive: [[path, bytes]] */
export function untar(tar) {
  const out = [];
  const dec = new TextDecoder();
  const field = (o, n) => { const s = dec.decode(tar.subarray(o, o + n)); const z = s.indexOf('\0'); return z < 0 ? s : s.slice(0, z); };
  for (let at = 0; at + 512 <= tar.length;) {
    if (tar[at] === 0) break;
    const name = field(at, 100), prefix = field(at + 345, 155);
    const size = parseInt(field(at + 124, 12).trim() || '0', 8);
    const type = String.fromCharCode(tar[at + 156]);
    const path = prefix ? `${prefix}/${name}` : name;
    if (type === '0' || type === '\0') out.push([path, tar.subarray(at + 512, at + 512 + size)]);
    at += 512 + Math.ceil(size / 512) * 512;
  }
  return out;
}

async function gunzip(stream, onBytes) {
  const reader = stream.pipeThrough(new DecompressionStream('gzip')).getReader();
  const parts = [];
  let total = 0;
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    parts.push(value); total += value.length;
    onBytes?.(total);
  }
  const out = new Uint8Array(total);
  let at = 0;
  for (const p of parts) { out.set(p, at); at += p.length; }
  return out;
}

/**
 * Downloads and unpacks the tools. getAsset(name) gives a ReadableStream of the file (fetch(...).body in a page).
 * onProgress(fraction) as the bytes come in.
 */
export async function loadTools(getAsset, onProgress = () => {}) {
  const manifest = JSON.parse(new TextDecoder().decode(await gunzipless(await getAsset('manifest.json'))));
  const total = Object.values(manifest.files).reduce((n, f) => n + f.unpacked, 0);
  const done = {};
  const tick = (name) => (n) => { done[name] = n; onProgress(Object.values(done).reduce((a, b) => a + b, 0) / total); };
  const [kitTar, llvm, lite] = await Promise.all(['kit.tar.gz', 'llvm.wasm.gz', 'rexglue-lite.wasm.gz']
    .map(async (name) => gunzip(await getAsset(name), tick(name))));
  const [llvmModule, liteModule] = await Promise.all([WebAssembly.compile(llvm), WebAssembly.compile(lite)]);
  return { info: manifest.kit, files: untar(kitTar), modules: { llvm: llvmModule, lite: liteModule } };
}

async function gunzipless(stream) {
  return new Uint8Array(await new Response(stream).arrayBuffer());
}

class Pool {
  constructor(count, makeWorker) {
    this.workers = Array.from({ length: count }, () => makeWorker());
    this.idle = [...this.workers];
    this.waiting = [];
    this.nextId = 1;
    this.pending = new Map();
    for (const w of this.workers) {
      w.onmessage = (e) => {
        const m = e.data;
        if (m.type === 'ready') { w.readyResolve?.(); return; }
        const p = this.pending.get(m.id);
        this.pending.delete(m.id);
        this.release(w);
        p.resolve(m);
      };
      w.onerror = (e) => { for (const p of this.pending.values()) p.reject(new BuildError(`A worker failed: ${e.message}`)); };
    }
  }
  send(w, msg) { return new Promise((resolve) => { w.readyResolve = resolve; w.postMessage(msg); }); }
  broadcast(msg) { return Promise.all(this.workers.map((w) => this.send(w, msg))); }
  release(w) { const next = this.waiting.shift(); if (next) next(w); else this.idle.push(w); }
  acquire() { return this.idle.length ? Promise.resolve(this.idle.pop()) : new Promise((r) => this.waiting.push(r)); }
  async run(job) {
    const w = await this.acquire();
    const id = this.nextId++;
    return new Promise((resolve, reject) => {
      this.pending.set(id, { resolve, reject });
      w.postMessage({ type: 'run', id, ...job });
    });
  }
  close() { for (const w of this.workers) w.terminate(); }
}

/**
 * Recompiles, compiles and links the game; returns the NRO. makeWorker() gives a new worker running worker.mjs.
 * onStep(name, done, total) reports progress; log(text) the tools' messages.
 */
export async function buildNro(game, tools, { workers = 2, makeWorker, onStep = () => {}, log = () => {} }) {
  const { info, files } = tools;
  const kit = new Map(files.filter(([p]) => p.startsWith('kit/')).map(([p, b]) => [p.slice(4), b]));
  const text = (b) => new TextDecoder().decode(b);
  const flags = ['-nostdinc++', ...info.flags.map((f) => f.replaceAll('{kit}', '/kit').replaceAll('{game}', '/project'))];
  const fail = (what, r) => { throw new BuildError(`${what} failed:\n${r.log.slice(-40).join('\n')}`); };

  // Each worker: the kit's headers and game code, and Clang's own headers in /usr/include
  const base = [];
  for (const [p, b] of files) {
    if (p.startsWith('kit/include/') || p.startsWith('kit/game/')) base.push([`/${p}`, b]);
    else if (p.startsWith('clang-include/')) base.push([`/usr/include/${p.slice('clang-include/'.length)}`, b]);
  }
  base.push(['/build/objects/.keep', new Uint8Array(0)]); // the output folders must exist
  const pool = new Pool(workers, makeWorker);
  try {
    await pool.broadcast({ type: 'init', modules: tools.modules, files: base });

    // 1. Recompile
    onStep('recompile', 0, 1);
    let manifest = text(kit.get('game/naughtybear_manifest.toml'));
    manifest = manifest.replace('game_root = "../work/game"', 'game_root = "/game"')
      .replace('file_path = "../work/game/Default.xex"', 'file_path = "/game/Default.xex"');
    const inputs = [['/project/naughtybear_manifest.toml', new TextEncoder().encode(manifest)], ['/game/Default.xex', game.xex]];
    for (const [p, b] of kit) if (p.startsWith('game/src/')) inputs.push([`/project/src/${p.slice('game/src/'.length)}`, b]);
    const rec = await pool.run({ module: 'lite', args: ['rexglue-lite', 'naughtybear_manifest.toml', '1'],
      env: { PWD: '/project' }, inputs, collect: '/project/generated' });
    rec.log.forEach(log);
    if (rec.code !== 0) fail('Recompiling', rec);
    const generated = new Map(rec.outputs);
    onStep('recompile', 1, 1);

    // 2. Headers to every worker, the precompiled header, then every file
    const gen = '/project/generated/default';
    const headers = [...generated].filter(([p]) => p.endsWith('.h'));
    await pool.broadcast({ type: 'files', files: headers });
    onStep('compile', 0, 1);
    const pch = await pool.run({ module: 'llvm', args: ['clang++', ...flags, '-x', 'c++-header', `${gen}/naughtybear_pch.h`,
      '-o', '/build/naughtybear_pch.pch'], inputs: [], outputs: ['/build/naughtybear_pch.pch'] });
    if (pch.code !== 0) fail('The precompiled header', pch);
    await pool.broadcast({ type: 'files', files: pch.outputs });
    const sources = [...generated.keys()].filter((p) => p.startsWith(`${gen}/`) && p.endsWith('.cpp') && !p.includes('naughtybear_register'))
      .sort().map((p) => [p, generated.get(p)]);
    sources.push(['/kit/game/register.cpp', null], ['/kit/game/hooks.cpp', null]);
    let done = 0;
    const objects = await Promise.all(sources.map(async ([path, bytes]) => {
      const stem = path.split('/').at(-1).replace(/\.cpp$/, '');
      const out = `/build/objects/${stem}.o`;
      const r = await pool.run({ module: 'llvm', args: ['clang++', ...flags, '-include-pch', '/build/naughtybear_pch.pch', '-c', path, '-o', out],
        inputs: bytes ? [[path, bytes]] : [], outputs: [out] });
      if (r.code !== 0 || !r.outputs.length) fail(`Compiling ${stem}`, r);
      onStep('compile', ++done, sources.length);
      return r.outputs[0];
    }));
    generated.clear();

    // 3. Link, as tools/builder/build_pack.py does
    onStep('link', 0, 1);
    const lib = (f) => `/kit/lib/${f}`;
    const args = ['-EL', '-m', 'aarch64elf', '-T', '/kit/switch.ld', '-pie', '--no-dynamic-linker', '--gc-sections',
      '-z', 'text', '-z', 'now', '-z', 'nodynamic-undefined-weak', '-z', 'pack-relative-relocs', '--build-id=sha1',
      '-o', '/build/naughty-bear.elf', ...info.start.map(lib), '--undefined=main', ...info.wrap.map((n) => `--wrap=${n}`),
      ...objects.map(([p]) => p), '--whole-archive', ...info.whole.map(lib), '--no-whole-archive',
      '--start-group', ...info.rest.map(lib), '--end-group', ...info.end.map((f) => (f.startsWith('--') ? f : lib(f)))];
    const libs = [...kit].filter(([p]) => p.startsWith('lib/') || p === 'switch.ld').map(([p, b]) => [`/kit/${p}`, b]);
    const linked = await pool.run({ module: 'llvm', args: ['ld.lld', ...args], inputs: [...objects, ...libs],
      outputs: ['/build/naughty-bear.elf'] });
    if (linked.code !== 0 || !linked.outputs.length) fail('Linking', linked);
    onStep('link', 1, 1);

    // 4. The NRO, with the icon from the game's own art
    let icon = new Uint8Array(0);
    try { if (game.nxeart) icon = iconFromNxeart(game.nxeart) || icon; } catch (e) { log(`No icon: ${e.message}`); }
    const nro = elfToNro(linked.outputs[0][1], makeNacp(info.name, info.author, info.port_version), icon);
    return { nro, sha256: await sha256(nro), icon };
  } finally {
    pool.close();
  }
}
