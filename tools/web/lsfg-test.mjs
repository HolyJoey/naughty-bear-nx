// site/lsfg.mjs: made-up files only, and any real ones named on the command line (what it says of each).
//   node tools/web/lsfg-test.mjs [file.dll ...]
import { readFileSync } from 'node:fs';
import { isLossless } from '../../site/lsfg.mjs';

// A DLL-shaped file with nothing in it but resources: [number, first four bytes]
function dll(shaders, size = 1 << 20) {
  const b = new Uint8Array(size), d = new DataView(b.buffer);
  const u16 = (o, v) => d.setUint16(o, v, true), u32 = (o, v) => d.setUint32(o, v >>> 0, true);
  u16(0, 0x5a4d); u32(0x3c, 0x80); u32(0x80, 0x4550); u16(0x86, 1); u16(0x94, 0xf0); u16(0x98, 0x20b);
  const R = 0x1000, at = 0x200;
  u32(0x98 + 112 + 16, R);
  const s = 0x98 + 0xf0;
  u32(s + 8, size - at); u32(s + 12, R); u32(s + 16, size - at); u32(s + 20, at);
  u16(at + 14, 1); u32(at + 16, 10); u32(at + 20, 0x80000018);
  u16(at + 0x18 + 14, shaders.length);
  let next = 0x18 + 16 + 8 * shaders.length;
  shaders.forEach(([id, magic], i) => {
    u32(at + 0x18 + 16 + 8 * i, id); u32(at + 0x18 + 20 + 8 * i, 0x80000000 + next);
    u16(at + next + 14, 1); u32(at + next + 16, 1033); u32(at + next + 20, next + 24);
    u32(at + next + 24, R + next + 40); u32(at + next + 28, 64); u32(at + next + 40, magic);
    next += 104;
  });
  return b;
}
const run = (first, n, magic) => Array.from({ length: n }, (_, i) => [first + i, magic]);
const S = 0x07230203, D = 0x43425844;
const cases = [
  ['SPIR-V, both sets', dll(run(303, 98, S)), true],
  ['both kinds', dll([...run(255, 48, D), ...run(303, 98, S)]), true],
  ['DXBC only', dll(run(255, 48, D)), true],
  ['one DXBC missing', dll(run(255, 47, D)), false],
  ['a gap in the SPIR-V', dll([...run(303, 97, S), [500, S]]), false],
  ['no shaders', dll([]), false],
  ['empty', new Uint8Array(0), false],
  ['text', new Uint8Array(1 << 17).fill(65), false],
  ['cut short', dll(run(303, 98, S)).slice(0, 70000).fill(255, 0x210), false],
];
let bad = 0;
for (const [name, bytes, want] of cases) if (isLossless(bytes) !== want) { console.log('WRONG:', name); bad++; }
// Damaged at random places: an answer, never an exception
for (let i = 0; i < 3000; i++) { const b = dll(run(255, 48, D), 1 << 17); for (let k = 0; k < 6; k++) b[(Math.random() * 6000) | 0] = Math.random() * 256; isLossless(b); }
console.log(`${cases.length} cases, ${bad} wrong`);
for (const f of process.argv.slice(2)) console.log(f.split('/').slice(-2).join('/'), isLossless(new Uint8Array(readFileSync(f))));
process.exit(bad ? 1 : 0);
