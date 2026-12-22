// A copy of the game as files: node unpack.mjs <god.mjs> <kit's shader tools> <copy> <folder>
// The copy: a disc image (.iso), a Games on Demand package (its header file, or a folder with it in it), or its data folder.
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';

const [god, tools, copy, folder] = process.argv.slice(2).map((p) => path.resolve(p));
const { openGoD } = await import(pathToFileURL(god).href);
const { listXiso } = await import(pathToFileURL(path.join(tools, 'lib/xiso.js')).href);
const stop = (text) => { console.error(text); process.exit(1); };

function reader(file) {
  const fd = fs.openSync(file, 'r'), { size } = fs.fstatSync(fd);
  const read = async (offset, length) => {
    const buffer = Buffer.alloc(Math.max(0, Math.min(length, size - offset)));
    for (let at = 0; at < buffer.length;) {
      const n = fs.readSync(fd, buffer, at, buffer.length - at, offset + at);
      if (!n) stop(`${file} is cut short`);
      at += n;
    }
    return new Uint8Array(buffer.buffer, buffer.byteOffset, buffer.length);
  };
  return { size, read };
}

// The package's header file: next to it there is a folder with its name and .data
function packageIn(place) {
  if (fs.statSync(place).isFile()) return fs.existsSync(`${place}.data`) ? place : null;
  if (place.endsWith('.data')) return packageIn(place.slice(0, -5));
  for (const name of fs.readdirSync(place)) {
    const at = path.join(place, name);
    if (fs.existsSync(`${at}.data`) && fs.statSync(at).isFile()) return at;
  }
  for (const name of fs.readdirSync(place)) {
    const at = path.join(place, name), found = fs.statSync(at).isDirectory() ? packageIn(at) : null;
    if (found) return found;
  }
  return null;
}

async function save(name, chunks) {
  const at = path.join(folder, ...name.split('/'));
  if (!at.startsWith(folder + path.sep)) stop(`a file outside the folder: ${name}`);
  fs.mkdirSync(path.dirname(at), { recursive: true });
  const fd = fs.openSync(at, 'w');
  for await (const chunk of chunks) fs.writeSync(fd, chunk);
  fs.closeSync(fd);
}

const header = packageIn(copy);
let count = 0;
if (header) {
  const data = fs.readdirSync(`${header}.data`).filter((n) => /^Data\d+$/i.test(n)).sort().map((n) => reader(path.join(`${header}.data`, n)));
  const game = await openGoD(new Uint8Array(fs.readFileSync(header)), data);
  for (const entry of game.entries) if (!entry.directory) { await save(entry.path, game.readFile(entry)); count++; }
} else if (fs.statSync(copy).isFile()) {
  const image = reader(copy), files = await listXiso(image.read, image.size);
  if (!files) stop('this is not an Xbox 360 disc image or Games on Demand package');
  for (const { path: name, offset, size } of files) {
    await save(name, (async function* () { for (let at = 0; at < size; at += 8 << 20) yield image.read(offset + at, Math.min(8 << 20, size - at)); })());
    count++;
  }
} else stop(`no copy of the game in ${copy}`);
console.log(`${count} files`);
