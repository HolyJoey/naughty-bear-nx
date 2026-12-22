// Naughty Bear's packages (.lu), unpacked: what the game's own loader does with them.
//
// Big endian. The header is at 0x20: the word at +0x14 is the place of a table (from the header) with the kind (0 stored,
// 2 LZX), the unpacked size, the size of a chunk (1 MB), the number of chunks and the place of their packed sizes; the
// word at +0x20 is the place of the data. A chunk as big packed as unpacked is stored. Each chunk is a stream of its own,
// in frames of 32 KB: two bytes of packed size, or 0xFF, two bytes of unpacked size and two of packed size.
//
// LZX as the Xbox 360's XMemCompress writes it, with a window of 1 MB: no padding byte after a stored block of odd length.

const FRAME = 0x8000;
const SLOTS = 42;  // position slots of a 1 MB window
const MAIN = 256 + 8 * SLOTS, LENGTHS = 249, MAIN_BITS = 12, LENGTH_BITS = 12;
const EXTRA = new Uint8Array(SLOTS), BASE = new Uint32Array(SLOTS);
for (let i = 0, at = 0; i < SLOTS; i++) {
  EXTRA[i] = i < 4 ? 0 : i < 36 ? (i >> 1) - 1 : 17;
  BASE[i] = at;
  at += 2 ** EXTRA[i];
}

const damaged = (why) => new Error(`damaged package (${why})`);

// Canonical codes of up to 16 bits: a table for the first `bits`, longer ones by their first code of each length.
class Tree {
  constructor(size, bits) {
    this.lengths = new Uint8Array(size);
    this.bits = bits;
    this.table = new Uint16Array(1 << bits);  // symbol << 4 | length; 0: longer, or none
    this.first = new Uint32Array(18);
    this.start = new Uint32Array(18);
    this.sorted = new Uint16Array(size);
    this.empty = true;
  }

  build() {
    const { lengths, bits, table, first, start, sorted } = this;
    const count = new Uint32Array(18);
    for (const n of lengths) count[n]++;
    this.empty = count[0] === lengths.length;
    count[0] = 0;
    let code = 0, at = 0;
    for (let n = 1; n <= 16; n++) {
      code = (code + count[n - 1]) << 1;
      first[n] = code;
      start[n] = at;
      at += count[n];
      if (code + count[n] > 1 << n) throw damaged('code lengths');
    }
    this.count = count;
    const next = start.slice();
    for (let s = 0; s < lengths.length; s++) if (lengths[s]) sorted[next[lengths[s]]++] = s;
    table.fill(0);
    for (let n = 1; n <= bits; n++)
      for (let i = 0; i < count[n]; i++) {
        const from = (first[n] + i) << (bits - n);
        table.fill(sorted[start[n] + i] << 4 | n, from, from + (1 << (bits - n)));
      }
  }
}

class Lzx {
  constructor() {
    this.main = new Tree(MAIN, MAIN_BITS);
    this.length = new Tree(LENGTHS, LENGTH_BITS);
    this.aligned = new Tree(8, 7);
    this.pre = new Tree(20, 8);
  }

  // The bits: 16 bit words, low byte first, the high bit of a word first. At most 16 at a time.
  peek(n) {
    while (this.left < n) {
      const at = this.at;
      this.hold = (this.hold << 16 | (at < this.end ? this.input[at] : 0) | (at + 1 < this.end ? this.input[at + 1] << 8 : 0)) >>> 0;
      this.at = at + 2;
      this.left += 16;
    }
    return this.hold >>> (this.left - n) & ((1 << n) - 1);
  }

  take(n) {
    if (n === 0) return 0;
    if (n > 16) return this.take(n - 16) * 65536 + this.take(16);
    const v = this.peek(n);
    this.left -= n;
    return v;
  }

  symbol(tree) {
    const v = this.peek(16), hit = tree.table[v >>> (16 - tree.bits)];
    if (hit) { this.left -= hit & 15; return hit >> 4; }
    for (let n = tree.bits + 1; n <= 16; n++) {
      const i = (v >>> (16 - n)) - tree.first[n];
      if (i >= 0 && i < tree.count[n]) { this.left -= n; return tree.sorted[tree.start[n] + i]; }
    }
    throw damaged('code');
  }

  readLengths(tree, from, to) {
    const { pre } = this, { lengths } = tree;
    for (let i = 0; i < 20; i++) pre.lengths[i] = this.take(4);
    pre.build();
    const run = (i, n, v) => {
      if (i + n > lengths.length) throw damaged('lengths');
      lengths.fill(v, i, i + n);
      return i + n;
    };
    for (let i = from; i < to;) {
      const s = this.symbol(pre);
      if (s === 17) i = run(i, this.take(4) + 4, 0);
      else if (s === 18) i = run(i, this.take(5) + 20, 0);
      else if (s === 19) { const n = this.take(1) + 4; i = run(i, n, (lengths[i] - this.symbol(pre) + 17) % 17); }
      else { lengths[i] = (lengths[i] - s + 17) % 17; i++; }
    }
  }

  // One chunk: input[at, end) into output[to, to + size)
  chunk(input, at, end, output, to, size) {
    this.input = input;
    this.main.lengths.fill(0);
    this.length.lengths.fill(0);
    let r0 = 1, r1 = 1, r2 = 1, kind = 0, block = 0, started = false;
    const stop = to + size, begin = to;
    while (to < stop) {
      let unpacked = FRAME, packed;
      if (input[at] === 0xFF) {
        unpacked = input[at + 1] << 8 | input[at + 2];
        packed = input[at + 3] << 8 | input[at + 4];
        at += 5;
      } else {
        packed = input[at] << 8 | input[at + 1];
        at += 2;
      }
      const frameEnd = to + unpacked;
      if (!packed || at + packed > end || frameEnd > stop) throw damaged('frame');
      this.at = at;
      this.end = at += packed;
      this.hold = this.left = 0;
      if (!started) {
        if (this.take(1)) throw damaged('x86 code');  // never in this game
        started = true;
      }
      while (to < frameEnd) {
        if (block === 0) {
          kind = this.take(3);
          block = this.take(8) << 16 | this.take(16);
          if (kind === 1 || kind === 2) {
            if (kind === 2) {
              for (let i = 0; i < 8; i++) this.aligned.lengths[i] = this.take(3);
              this.aligned.build();
            }
            this.readLengths(this.main, 0, 256);
            this.readLengths(this.main, 256, MAIN);
            this.main.build();
            this.readLengths(this.length, 0, LENGTHS);
            this.length.build();
          } else if (kind === 3) {
            let p = this.left === 0 ? this.at + 2 : this.at - (this.left >= 16 ? 2 : 0);
            const word = () => { p += 4; return (input[p - 4] | input[p - 3] << 8 | input[p - 2] << 16 | input[p - 1] << 24) >>> 0; };
            r0 = word(); r1 = word(); r2 = word();
            this.at = p;
            this.hold = this.left = 0;
          } else throw damaged(`block ${kind}`);
          if (block === 0) throw damaged('empty block');
        }
        if (kind === 3) {
          const n = Math.min(block, frameEnd - to);
          if (this.at + n > this.end) throw damaged('stored block');
          output.set(input.subarray(this.at, this.at + n), to);
          this.at += n;
          to += n;
          block -= n;
          continue;
        }
        const s = this.symbol(this.main);
        if (s < 256) { output[to++] = s; block--; continue; }
        let n = s & 7, offset;
        const slot = (s - 256) >> 3;
        if (n === 7) {
          if (this.length.empty) throw damaged('length');
          n += this.symbol(this.length);
        }
        n += 2;
        if (slot === 0) offset = r0;
        else if (slot === 1) { offset = r1; r1 = r0; r0 = offset; }
        else if (slot === 2) { offset = r2; r2 = r0; r0 = offset; }
        else {
          const e = EXTRA[slot];
          offset = BASE[slot] - 2 + (kind === 2 && e >= 3 ? this.take(e - 3) * 8 + this.symbol(this.aligned) : this.take(e));
          r2 = r1; r1 = r0; r0 = offset;
        }
        if (offset > to - begin || to + n > frameEnd || n > block) throw damaged('match');
        for (const last = to + n; to < last; to++) output[to] = output[to - offset];
        block -= n;
      }
    }
  }
}

// The unpacked bytes of a package, or null when the file isn't one (the game's file lists have the same names' endings).
export function unpackLu(file) {
  if (file.length < 0x60 || file[0] !== 3 || file[1] !== 0x78 || file[2] !== 0x33 || file[3] !== 0x36) return null;
  const view = new DataView(file.buffer, file.byteOffset, file.byteLength);
  const at = (o) => { if (o + 4 > file.length) throw damaged('header'); return view.getUint32(o); };
  const table = 0x20 + at(0x34), kind = at(table), total = at(table + 4), size = at(table + 8);
  let from = 0x20 + at(0x40);
  if (kind === 0) {
    if (from + total > file.length) throw damaged('stored size');
    return file.slice(from, from + total);
  }
  const count = at(table + 20), list = 0x20 + at(table + 16);
  if (kind !== 2 || !size || count !== Math.ceil(total / size)) throw damaged('table');
  const out = new Uint8Array(total), lzx = new Lzx();
  for (let i = 0; i < count; i++) {
    const packed = at(list + 4 * i), to = i * size, unpacked = Math.min(size, total - to);
    if (from + packed > file.length) throw damaged('chunk');
    if (packed === unpacked) out.set(file.subarray(from, from + packed), to);
    else lzx.chunk(file, from, from + packed, out, to, unpacked);
    from += packed;
  }
  return out;
}
