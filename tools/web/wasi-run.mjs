// wasi-run.mjs <program.wasm> [args...]: runs a WASI program with / mapped to the real root and the current folder kept.
import { readFile } from 'node:fs/promises'; import { WASI } from 'node:wasi';
const wasi = new WASI({ version: 'preview1', args: process.argv.slice(2), env: { ...process.env, PWD: process.cwd() }, preopens: { '/': '/' }, returnOnExit: true });
const t0 = Date.now();
const m = await WebAssembly.compile(await readFile(process.argv[2]));
const code = wasi.start(await WebAssembly.instantiate(m, wasi.getImportObject()));
console.error(`[wasi-run] ${((Date.now() - t0) / 1000).toFixed(1)} s, exit ${code}`);
process.exitCode = code;
