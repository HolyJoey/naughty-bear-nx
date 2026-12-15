// A Web Worker that runs WebAssembly tools (Clang, lld, the recompiler) on files in memory. Each worker keeps a base
// set of files (the kit's headers, ...); each job adds its inputs, runs one tool, sends back the outputs and removes
// what it added.
//
// Messages in:  { type: 'init', modules: { name: WebAssembly.Module }, files: [[path, bytes]] }
//               { type: 'files', files: [[path, bytes]] }                       (more base files)
//               { type: 'run', id, module, args, env, inputs: [[path, bytes]], outputs: [path], collect: folder }
// Messages out: { type: 'ready' } after init and files; { type: 'done', id, code, log, outputs: [[path, bytes]] }

import { MemFS, runWasi } from './wasi.mjs';

const fs = new MemFS();
let modules = {};

function remove(path) {
  const parts = MemFS.parts(path);
  const dir = fs.lookup(parts.slice(0, -1).join('/'));
  dir?.entries?.delete(parts.at(-1));
}

function handle(msg, reply) {
  if (msg.type === 'init' || msg.type === 'files') {
    if (msg.modules) modules = msg.modules;
    for (const [path, bytes] of msg.files) fs.writeFile(path, bytes);
    reply({ type: 'ready' });
    return;
  }
  if (msg.type !== 'run') return;
  for (const [path, bytes] of msg.inputs) fs.writeFile(path, bytes);
  const log = [];
  let code;
  try {
    code = runWasi(modules[msg.module], {
      args: msg.args, env: msg.env || {}, fs,
      stdout: (l) => log.push(l), stderr: (l) => log.push(l),
    });
  } catch (e) {
    code = -1;
    log.push(`${e.name}: ${e.message}`);
  }
  const outputs = [];
  for (const path of msg.outputs || []) {
    const node = fs.lookup(path);
    if (node && node.size !== undefined) outputs.push([path, node.bytes().slice()]);
    remove(path);
  }
  if (msg.collect) {
    for (const [rel, bytes] of fs.walk(msg.collect)) outputs.push([`${msg.collect}/${rel}`, bytes.slice()]);
    remove(msg.collect);
  }
  for (const [path] of msg.inputs) remove(path);
  reply({ type: 'done', id: msg.id, code, log, outputs }, outputs.map(([, b]) => b.buffer));
}

if (typeof self !== 'undefined' && typeof self.postMessage === 'function' && typeof process === 'undefined') {
  self.onmessage = (e) => handle(e.data, (m, transfer) => self.postMessage(m, transfer));
} else {
  // Node (worker_threads), for testing the page's build outside a browser
  const { parentPort } = await import('node:worker_threads');
  parentPort.on('message', (m) => handle(m, (r, transfer) => parentPort.postMessage(r, transfer)));
}
