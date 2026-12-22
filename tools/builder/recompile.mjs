// The game's code as C++ on this computer: node recompile.mjs <recompiler.mjs> <our lib folder> <kit's shader tools> <project folder>
// The project folder has app/ with the manifest and app/assets/default.xex; the result goes into its app/generated and
// out/renut_image.bin.
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';

const [recompiler, lib, tools, project] = process.argv.slice(2).map((p) => path.resolve(p));
const load = (...p) => import(pathToFileURL(path.join(...p)).href);
const { recompile } = await load(lib, 'recompile.js');
const { readXexImage } = await load(tools, 'lib/xex.js');
const { lzxStep } = await load(tools, 'lib/sources.js');
const app = path.join(project, 'app'), xex = new Uint8Array(fs.readFileSync(path.join(app, 'assets/default.xex')));
const lzx = await (await load(tools, 'wasm/lzx.mjs')).default({ print: () => {}, printErr: () => {} });
const read = await readXexImage(xex, lzxStep(lzx)), files = {};
for (const name of [...fs.readdirSync(app).filter((n) => n.endsWith('.toml')), ...fs.readdirSync(path.join(app, 'config')).map((n) => `config/${n}`)])
  files[`app/${name}`] = new Uint8Array(fs.readFileSync(path.join(app, name)));
const result = await recompile((await load(recompiler)).default, { project: files, xex, image: read.image ?? read });
const out = path.join(app, 'generated');
for (const [name, bytes] of result.files) {
  fs.mkdirSync(path.dirname(path.join(out, name)), { recursive: true });
  fs.writeFileSync(path.join(out, name), bytes);
}
fs.mkdirSync(path.join(project, 'out'), { recursive: true });
fs.writeFileSync(path.join(project, 'out/renut_image.bin'), result.image);
console.log(`${result.files.size} files`);
