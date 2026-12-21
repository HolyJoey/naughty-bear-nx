// wasm-cc.mjs <llvm.wasm> <resource include dir> -- <args...>   (ARGV0=ld.lld for the linker; default clang++)
// Runs the WebAssembly Clang (WASI) on this computer. Folders: / is mapped to the real root (read and write), and the
// resource headers to /usr/include, where this Clang looks for its own headers.
import { readFile } from 'node:fs/promises';
import { WASI } from 'node:wasi';
const [wasmPath, resource, sep, ...args] = process.argv.slice(2);
const wasi = new WASI({
  version: 'preview1',
  args: [process.env.ARGV0 || 'clang++', ...args],
  env: {},
  preopens: { '/usr/include': resource, '/': '/' },
  returnOnExit: true,
});
const t0 = Date.now();
const module = await WebAssembly.compile(await readFile(wasmPath));
const t1 = Date.now();
const instance = await WebAssembly.instantiate(module, wasi.getImportObject());
const code = wasi.start(instance);
console.error(`[wasm-cc] compile of the compiler ${t1 - t0} ms, run ${Date.now() - t1} ms, exit ${code}`);
process.exit(code);
