// A zip (stored, no compression) as a Blob, built a file at a time. For browsers that can't write to a folder.
//   const zip = new ZipWriter();  await zip.add('a/b.txt', chunks);  const blob = zip.finish();
// chunks: an async iterable of Uint8Array, or one Uint8Array. Fixed dates (1980), so the same files give the same zip.

const CRC_TABLE = (() => {
  const t = new Uint32Array(256);
  for (let n = 0; n < 256; n++) {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    t[n] = c >>> 0;
  }
  return t;
})();

export function crc32(bytes, crc = 0) {
  let c = ~crc >>> 0;
  for (let i = 0; i < bytes.length; i++) c = CRC_TABLE[(c ^ bytes[i]) & 255] ^ (c >>> 8);
  return ~c >>> 0;
}

const DOS_DATE = (0 << 9) | (1 << 5) | 1; // 1980-01-01

export class ZipWriter {
  constructor() { this.parts = []; this.central = []; this.offset = 0; this.count = 0; }

  async add(path, chunks) {
    const name = new TextEncoder().encode(path);
    const data = [];
    let crc = 0, size = 0;
    const list = chunks instanceof Uint8Array ? [chunks] : chunks;
    for await (const chunk of list) { crc = crc32(chunk, crc); size += chunk.length; data.push(chunk); }
    if (size >= 0xffffffff || this.offset >= 0xffffffff) throw new Error('The zip would be over 4 GB.');
    const local = new Uint8Array(30 + name.length);
    const l = new DataView(local.buffer);
    l.setUint32(0, 0x04034b50, true);
    l.setUint16(4, 20, true);
    l.setUint16(6, 0x0800, true); // names are UTF-8
    l.setUint16(8, 0, true);
    l.setUint16(10, 0, true);
    l.setUint16(12, DOS_DATE, true);
    l.setUint32(14, crc, true);
    l.setUint32(18, size, true);
    l.setUint32(22, size, true);
    l.setUint16(26, name.length, true);
    local.set(name, 30);
    this.parts.push(local, new Blob(data));
    const entry = new Uint8Array(46 + name.length);
    const c = new DataView(entry.buffer);
    c.setUint32(0, 0x02014b50, true);
    c.setUint16(4, 20, true);
    c.setUint16(6, 20, true);
    c.setUint16(8, 0x0800, true);
    c.setUint16(14, DOS_DATE, true);
    c.setUint32(16, crc, true);
    c.setUint32(20, size, true);
    c.setUint32(24, size, true);
    c.setUint16(28, name.length, true);
    c.setUint32(38, path.endsWith('/') ? 0x10 : 0, true);
    c.setUint32(42, this.offset, true);
    entry.set(name, 46);
    this.central.push(entry);
    this.offset += local.length + size;
    this.count++;
  }

  finish() {
    if (this.count >= 0xffff) throw new Error('Too many files for a zip.');
    const centralSize = this.central.reduce((n, e) => n + e.length, 0);
    const end = new Uint8Array(22);
    const v = new DataView(end.buffer);
    v.setUint32(0, 0x06054b50, true);
    v.setUint16(8, this.count, true);
    v.setUint16(10, this.count, true);
    v.setUint32(12, centralSize, true);
    v.setUint32(16, this.offset, true);
    return new Blob([...this.parts, ...this.central, end], { type: 'application/zip' });
  }
}
