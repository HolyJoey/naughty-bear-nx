// The Homebrew Menu icon, from the player's own copy of the game: tools/builder/icon.py in JavaScript, giving the same
// bytes. The game's nxeart (an STFS package) holds nxeslot.jpg, 420x320; it is cropped, scaled to 256x256 and stored
// as a baseline JPEG.

const SIZE = 256;
const CROP = [15, 0, 405, 320];

export function fileFromPackage(pkg, name) {
  const magic = String.fromCharCode(...pkg.subarray(0, 4));
  if (!['PIRS', 'LIVE', 'CON '].includes(magic)) return null;
  const want = new TextEncoder().encode(name);
  for (let at = 0xc000; at < 0xd000; at += 0x40) {
    const e = pkg.subarray(at, at + 0x40);
    const length = e[0x28] & 0x3f;
    if (length !== want.length || !want.every((b, i) => e[i] === b)) continue;
    let block = e[0x2f] | (e[0x30] << 8) | (e[0x31] << 16);
    const size = ((e[0x34] << 24) >>> 0) + (e[0x35] << 16) + (e[0x36] << 8) + e[0x37];
    const out = new Uint8Array(size);
    let got = 0;
    while (got < size) {
      const hashes = Math.floor(block / 170) + (block >= 170 ? 1 : 0);
      const start = 0xc000 + (block + hashes) * 0x1000;
      const piece = pkg.subarray(start, start + Math.min(0x1000, size - got));
      if (!piece.length) return null;
      out.set(piece, got);
      got += piece.length;
      block++;
    }
    return out;
  }
  return null;
}

const ZIGZAG = [0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,
  7, 14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53,
  60, 61, 54, 47, 55, 62, 63];
// Python's math.cos values, exactly (JavaScript's Math.cos may differ in the last bit).
const COS = [[0.3535533905932738, 0.3535533905932738, 0.3535533905932738, 0.3535533905932738, 0.3535533905932738, 0.3535533905932738, 0.3535533905932738, 0.3535533905932738],
  [0.4903926402016152, 0.4157348061512726, 0.27778511650980114, 0.09754516100806417, -0.0975451610080641, -0.277785116509801, -0.4157348061512727, -0.4903926402016152],
  [0.46193976625564337, 0.19134171618254492, -0.19134171618254486, -0.46193976625564337, -0.4619397662556434, -0.19134171618254517, 0.191341716182545, 0.46193976625564326],
  [0.4157348061512726, -0.0975451610080641, -0.4903926402016152, -0.2777851165098011, 0.2777851165098009, 0.4903926402016152, 0.09754516100806439, -0.41573480615127256],
  [0.3535533905932738, -0.35355339059327373, -0.35355339059327384, 0.3535533905932737, 0.35355339059327384, -0.35355339059327334, -0.35355339059327356, 0.3535533905932733],
  [0.27778511650980114, -0.4903926402016152, 0.09754516100806415, 0.41573480615127273, -0.41573480615127256, -0.09754516100806401, 0.4903926402016153, -0.27778511650980076],
  [0.19134171618254492, -0.4619397662556434, 0.46193976625564326, -0.19134171618254495, -0.19134171618254528, 0.46193976625564337, -0.4619397662556432, 0.19134171618254478],
  [0.09754516100806417, -0.2777851165098011, 0.41573480615127273, -0.4903926402016153, 0.4903926402016152, -0.4157348061512725, 0.27778511650980076, -0.09754516100806429]];

const clampByte = (v) => (v < 0 ? 0 : v > 255 ? 255 : Math.trunc(v + 0.5));
// Python's round(): halves go to the even neighbour.
const roundEven = (x) => {
  const f = Math.floor(x), d = x - f;
  if (d > 0.5) return f + 1;
  if (d < 0.5) return f;
  return f % 2 === 0 ? f : f + 1;
};

export function jpegDecode(data) {
  if (data[0] !== 0xff || data[1] !== 0xd8) throw new Error('not a JPEG');
  const qt = {}, huff = {}, comps = [];
  let restart = 0, width = 0, height = 0, pos = 2;
  const u16 = (o) => (data[o] << 8) | data[o + 1];
  for (;;) {
    while (data[pos] === 0xff && data[pos + 1] === 0xff) pos++;
    const marker = data[pos + 1];
    const length = u16(pos + 2);
    const body = data.subarray(pos + 4, pos + 2 + length);
    pos += 2 + length;
    if (marker === 0xdb) {
      for (let i = 0; i < body.length;) {
        const precision = body[i] >> 4, tid = body[i] & 15;
        const table = new Array(64).fill(0);
        for (let k = 0; k < 64; k++) table[ZIGZAG[k]] = precision ? (body[i + 1 + 2 * k] << 8) | body[i + 2 + 2 * k] : body[i + 1 + k];
        qt[tid] = table;
        i += 1 + (precision ? 128 : 64);
      }
    } else if (marker === 0xc4) {
      for (let i = 0; i < body.length;) {
        const id = body[i];
        const counts = body.subarray(i + 1, i + 17);
        const total = counts.reduce((a, b) => a + b, 0);
        const symbols = body.subarray(i + 17, i + 17 + total);
        const codes = new Map();
        let code = 0, k = 0;
        for (let size = 1; size <= 16; size++) {
          for (let j = 0; j < counts[size - 1]; j++) codes.set(size * 65536 + code++, symbols[k++]);
          code <<= 1;
        }
        huff[id] = codes;
        i += 17 + total;
      }
    } else if (marker === 0xc0 || marker === 0xc1) {
      height = (body[1] << 8) | body[2];
      width = (body[3] << 8) | body[4];
      for (let c = 0; c < body[5]; c++) {
        const [id, sampling, q] = body.subarray(6 + c * 3, 9 + c * 3);
        comps.push({ id, h: sampling >> 4, v: sampling & 15, q });
      }
    } else if (marker === 0xc2 || marker === 0xc3 || (marker >= 0xc5 && marker <= 0xcf && marker !== 0xc8 && marker !== 0xcc)) {
      throw new Error('only baseline JPEG is supported');
    } else if (marker === 0xdd) {
      restart = (body[0] << 8) | body[1];
    } else if (marker === 0xda) {
      for (let c = 0; c < body[0]; c++) {
        const id = body[1 + c * 2], tables = body[2 + c * 2];
        for (const comp of comps) if (comp.id === id) { comp.dc = huff[tables >> 4]; comp.ac = huff[0x10 | (tables & 15)]; }
      }
      break;
    } else if (marker === 0xd9) {
      throw new Error('no picture in the JPEG');
    }
  }
  const hmax = Math.max(...comps.map((c) => c.h)), vmax = Math.max(...comps.map((c) => c.v));
  const mcux = Math.ceil(width / (8 * hmax)), mcuy = Math.ceil(height / (8 * vmax));
  for (const c of comps) {
    c.w = mcux * c.h * 8; c.hgt = mcuy * c.v * 8;
    c.plane = new Uint8Array(c.w * c.hgt); c.pred = 0;
  }
  let acc = 0, n = 0;
  const bit = () => {
    if (n === 0) {
      let b = data[pos];
      if (b === 0xff) {
        if (data[pos + 1] === 0) pos += 2; else b = 0;
      } else pos++;
      acc = b; n = 8;
    }
    n--;
    return (acc >> n) & 1;
  };
  const receive = (count) => { let v = 0; for (let i = 0; i < count; i++) v = (v << 1) | bit(); return v; };
  const extend = (v, count) => (count && v < 1 << (count - 1) ? v - (1 << count) + 1 : v);
  const decode = (table) => {
    let code = 0;
    for (let size = 1; size <= 16; size++) {
      code = (code << 1) | bit();
      const s = table.get(size * 65536 + code);
      if (s !== undefined) return s;
    }
    throw new Error('bad Huffman code in the JPEG');
  };
  const block = (c, bx, by) => {
    const q = qt[c.q];
    const coef = new Array(64).fill(0);
    const t = decode(c.dc);
    c.pred += extend(receive(t), t);
    coef[0] = c.pred * q[0];
    for (let k = 1; k < 64;) {
      const rs = decode(c.ac);
      const r = rs >> 4, s = rs & 15;
      if (s === 0) { if (r !== 15) break; k += 16; continue; }
      k += r;
      coef[ZIGZAG[k]] = extend(receive(s), s) * q[ZIGZAG[k]];
      k++;
    }
    const tmp = [];
    for (let y = 0; y < 8; y++) {
      const row = [];
      for (let x = 0; x < 8; x++) { let s = 0; for (let u = 0; u < 8; u++) s += COS[u][x] * coef[y * 8 + u]; row.push(s); }
      tmp.push(row);
    }
    for (let y = 0; y < 8; y++) {
      const row = (by + y) * c.w + bx;
      for (let x = 0; x < 8; x++) {
        let v = 0;
        for (let k = 0; k < 8; k++) v += COS[k][y] * tmp[k][x];
        v += 128;
        c.plane[row + x] = clampByte(v);
      }
    }
  };
  let mcus = 0;
  for (let my = 0; my < mcuy; my++) {
    for (let mx = 0; mx < mcux; mx++) {
      if (restart && mcus && mcus % restart === 0) {
        n = 0;
        while (!(data[pos] === 0xff && data[pos + 1] >= 0xd0 && data[pos + 1] <= 0xd7)) pos++;
        pos += 2;
        for (const c of comps) c.pred = 0;
      }
      for (const c of comps) for (let v = 0; v < c.v; v++) for (let h = 0; h < c.h; h++) block(c, (mx * c.h + h) * 8, (my * c.v + v) * 8);
      mcus++;
    }
  }
  const rows = [];
  for (let y = 0; y < height; y++) {
    const line = new Uint8Array(width * 3);
    const samples = comps.map((c) => [c.plane, Math.floor((y * c.v) / vmax) * c.w, c.h]);
    for (let x = 0; x < width; x++) {
      const vals = samples.map(([p, row, h]) => p[row + Math.floor((x * h) / hmax)]);
      let r, g, b;
      if (vals.length === 1) r = g = b = vals[0];
      else {
        const yy = vals[0], cb = vals[1] - 128, cr = vals[2] - 128;
        r = yy + 1.402 * cr; g = yy - 0.344136 * cb - 0.714136 * cr; b = yy + 1.772 * cb;
      }
      line[x * 3] = clampByte(r); line[x * 3 + 1] = clampByte(g); line[x * 3 + 2] = clampByte(b);
    }
    rows.push(line);
  }
  return { width, height, rows };
}

export function cropScale(rows, [bx0, by0, bx1, by1], size) {
  const w = bx1 - bx0, h = by1 - by0, out = [];
  for (let oy = 0; oy < size; oy++) {
    const y0 = by0 + Math.floor((oy * h) / size);
    const y1 = Math.max(y0 + 1, by0 + Math.floor(((oy + 1) * h) / size));
    const line = new Uint8Array(size * 3);
    for (let ox = 0; ox < size; ox++) {
      const x0 = bx0 + Math.floor((ox * w) / size);
      const x1 = Math.max(x0 + 1, bx0 + Math.floor(((ox + 1) * w) / size));
      const n = (y1 - y0) * (x1 - x0);
      for (let k = 0; k < 3; k++) {
        let s = 0;
        for (let y = y0; y < y1; y++) for (let x = x0; x < x1; x++) s += rows[y][x * 3 + k];
        line[ox * 3 + k] = Math.floor((s + Math.floor(n / 2)) / n);
      }
    }
    out.push(line);
  }
  return out;
}

const Q_LUMA = [16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55, 14, 13, 16, 24, 40, 57, 69, 56, 14, 17,
  22, 29, 51, 87, 80, 62, 18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92, 49, 64, 78, 87, 103, 121,
  120, 101, 72, 92, 95, 98, 112, 100, 103, 99];
const Q_CHROMA = [17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99, 24, 26, 56, 99, 99, 99, 99, 99, 47,
  66, 99, 99, 99, 99, 99, 99, ...new Array(32).fill(99)];
const hex = (s) => Uint8Array.from(s.match(/../g), (h) => parseInt(h, 16));
const range12 = [...Array(12).keys()];
const DC_L = [[0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0], range12];
const DC_C = [[0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0], range12];
const AC_L = [[0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d], hex(
  '01020300041105122131410613516107227114328191a1082342b1c11552d1f02433627282090a161718191a25262728292a3435363738' +
  '393a434445464748494a535455565758595a636465666768696a737475767778797a838485868788898a92939495969798999aa2a3a4a5' +
  'a6a7a8a9aab2b3b4b5b6b7b8b9bac2c3c4c5c6c7c8c9cad2d3d4d5d6d7d8d9dae1e2e3e4e5e6e7e8e9eaf1f2f3f4f5f6f7f8f9fa')];
const AC_C = [[0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77], hex(
  '000102031104052131061241510761711322328108144291a1b1c109233352f0156272d10a162434e125f11718191a262728292a3536' +
  '3738393a434445464748494a535455565758595a636465666768696a737475767778797a82838485868788898a92939495969798999aa2' +
  'a3a4a5a6a7a8a9aab2b3b4b5b6b7b8b9bac2c3c4c5c6c7c8c9cad2d3d4d5d6d7d8d9dae2e3e4e5e6e7e8e9eaf2f3f4f5f6f7f8f9fa')];

const huffCodes = ([counts, symbols]) => {
  const codes = new Map();
  let code = 0, k = 0;
  for (let length = 1; length <= 16; length++) {
    for (let j = 0; j < counts[length - 1]; j++) codes.set(symbols[k++], [code++, length]);
    code <<= 1;
  }
  return codes;
};
const quant = (base, quality) => {
  const s = quality < 50 ? Math.floor(5000 / quality) : 200 - quality * 2;
  return base.map((q) => Math.min(255, Math.max(1, Math.floor((q * s + 50) / 100))));
};

export function jpegEncode(rows, size, quality = 92) {
  const ql = quant(Q_LUMA, quality), qc = quant(Q_CHROMA, quality);
  const hdc = [huffCodes(DC_L), huffCodes(DC_C), huffCodes(DC_C)];
  const hac = [huffCodes(AC_L), huffCodes(AC_C), huffCodes(AC_C)];
  const out = [];
  let acc = 0, nbits = 0;
  const bits = (code, n) => {
    acc = (acc << n) | code;
    nbits += n;
    while (nbits >= 8) {
      const byte = (acc >> (nbits - 8)) & 255;
      out.push(byte);
      if (byte === 0xff) out.push(0);
      nbits -= 8;
    }
    acc &= (1 << nbits) - 1;
  };
  const magnitude = (v) => {
    const n = v === 0 ? 0 : 32 - Math.clz32(Math.abs(v));
    return [n, v >= 0 ? v : v + (1 << n) - 1];
  };
  const planes = [0, 1, 2].map(() => Array.from({ length: size }, () => new Array(size).fill(0)));
  for (let y = 0; y < size; y++) {
    const row = rows[y];
    for (let x = 0; x < size; x++) {
      const r = row[x * 3], g = row[x * 3 + 1], b = row[x * 3 + 2];
      planes[0][y][x] = 0.299 * r + 0.587 * g + 0.114 * b - 128;
      planes[1][y][x] = -0.168736 * r - 0.331264 * g + 0.5 * b;
      planes[2][y][x] = 0.5 * r - 0.418688 * g - 0.081312 * b;
    }
  }
  const prevDc = [0, 0, 0];
  for (let by = 0; by < size; by += 8) {
    for (let bx = 0; bx < size; bx += 8) {
      for (let c = 0; c < 3; c++) {
        const p = planes[c], q = c === 0 ? ql : qc;
        const tmp = [];
        for (let y = 0; y < 8; y++) {
          const row = [];
          for (let u = 0; u < 8; u++) { let s = 0; for (let x = 0; x < 8; x++) s += COS[u][x] * p[by + y][bx + x]; row.push(s); }
          tmp.push(row);
        }
        const coef = new Array(64).fill(0);
        for (let v = 0; v < 8; v++) for (let u = 0; u < 8; u++) { let s = 0; for (let y = 0; y < 8; y++) s += COS[v][y] * tmp[y][u]; coef[v * 8 + u] = s; }
        const zz = ZIGZAG.map((z) => roundEven(coef[z] / q[z]));
        const d = zz[0] - prevDc[c];
        prevDc[c] = zz[0];
        let [n, m] = magnitude(d);
        bits(...hdc[c].get(n));
        if (n) bits(m, n);
        let run = 0;
        for (let i = 1; i < 64; i++) {
          if (zz[i] === 0) { run++; continue; }
          while (run > 15) { bits(...hac[c].get(0xf0)); run -= 16; }
          [n, m] = magnitude(zz[i]);
          bits(...hac[c].get((run << 4) | n));
          bits(m, n);
          run = 0;
        }
        if (run) bits(...hac[c].get(0x00));
      }
    }
  }
  if (nbits) bits((1 << (8 - nbits)) - 1, 8 - nbits);
  const seg = (marker, body) => [0xff, marker, (body.length + 2) >> 8, (body.length + 2) & 255, ...body];
  const head = [0xff, 0xd8, ...seg(0xe0, [0x4a, 0x46, 0x49, 0x46, 0, 1, 1, 0, 0, 1, 0, 1, 0, 0])];
  head.push(...seg(0xdb, [0, ...ZIGZAG.map((i) => ql[i]), 1, ...ZIGZAG.map((i) => qc[i])]));
  head.push(...seg(0xc0, [8, size >> 8, size & 255, size >> 8, size & 255, 3, 1, 0x11, 0, 2, 0x11, 1, 3, 0x11, 1]));
  for (const [id, [counts, symbols]] of [[0x00, DC_L], [0x10, AC_L], [0x01, DC_C], [0x11, AC_C]]) {
    head.push(...seg(0xc4, [id, ...counts, ...symbols]));
  }
  head.push(...seg(0xda, [3, 1, 0, 2, 0x11, 3, 0x11, 0, 0x3f, 0]));
  return Uint8Array.from([...head, ...out, 0xff, 0xd9]);
}

const square = (w, h) => {
  const side = Math.min(w, h), x = Math.floor((w - side) / 2), y = Math.floor((h - side) / 2);
  return [x, y, x + side, y + side];
};

/** The icon JPEG for the Homebrew Menu, or null if this copy has no dashboard art. */
export function iconFromNxeart(pkg) {
  const picture = fileFromPackage(pkg, 'nxeslot.jpg');
  if (!picture) return null;
  const { width, height, rows } = jpegDecode(picture);
  const box = width === 420 && height === 320 ? CROP : square(width, height);
  return jpegEncode(cropScale(rows, box, SIZE), SIZE);
}
