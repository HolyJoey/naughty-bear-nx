// The Switch's homebrew file format: tools/builder/nro.py in JavaScript, giving the same bytes (and so the same as
// devkitPro's elf2nro and nacptool for what the port uses).

const PAGE = 0x1000;
const page = (n) => Math.ceil(n / PAGE) * PAGE;

export function makeNacp(name, author, version) {
  const nacp = new Uint8Array(0x4000);
  const v = new DataView(nacp.buffer);
  const enc = (s, max) => new TextEncoder().encode(s).subarray(0, max);
  for (let i = 0; i < 12; i++) {
    nacp.set(enc(name, 0x1ff), i * 0x300);
    nacp.set(enc(author, 0xff), i * 0x300 + 0x200);
  }
  v.setUint32(0x3024, 0x100, true);
  v.setUint32(0x302c, 0xbff, true);
  v.setUint32(0x3034, 0x10000, true);
  nacp.set([0x0c, 0xff, 0xff, 0x0a, 0xff, 0x0c, 0x0c, 0x0c, 0x0c, 0x0c, 0x0d, 0x0d, ...new Array(20).fill(0xff)], 0x3040);
  nacp.set(enc(version, 0xf), 0x3060);
  v.setUint32(0x3080, 0x3e00000, true);
  v.setUint32(0x3088, 0x180000, true);
  v.setUint32(0x30f0, 0x102, true);
  return nacp;
}

/** elf: the linked program; icon: a 256x256 JPEG for the Homebrew Menu, or empty. Returns the NRO. */
export function elfToNro(elf, nacp = null, icon = new Uint8Array(0)) {
  const v = new DataView(elf.buffer, elf.byteOffset, elf.byteLength);
  if (v.getUint32(0, false) !== 0x7f454c46 || v.getUint16(0x12, true) !== 183) throw new Error('not an AArch64 ELF');
  const u64 = (o) => Number(v.getBigUint64(o, true));
  const phoff = u64(0x20), shoff = u64(0x28);
  const phentsize = v.getUint16(0x36, true), phnum = v.getUint16(0x38, true);
  const shentsize = v.getUint16(0x3a, true), shnum = v.getUint16(0x3c, true);
  const loads = [];
  for (let i = 0; i < phnum; i++) {
    const o = phoff + i * phentsize;
    if (v.getUint32(o, true) === 1) loads.push({ offset: u64(o + 8), vaddr: u64(o + 16), filesz: u64(o + 32), memsz: u64(o + 40) });
  }
  if (loads.length < 3) throw new Error('expected three loadable segments');
  const segments = [];
  let size = 0;
  for (const l of loads.slice(0, 3)) {
    segments.push({ vaddr: l.vaddr, size: page(l.filesz), data: elf.subarray(l.offset, l.offset + l.filesz) });
    size = page(size + page(l.filesz));
  }
  const last = loads[2];
  let bss = Math.max(0, last.memsz - page(last.filesz));
  bss = bss ? page(bss) : 0;

  let buildId = new Uint8Array(0x20);
  for (let i = 0; i < shnum; i++) {
    const o = shoff + i * shentsize;
    if (v.getUint32(o + 4, true) !== 7) continue; // SHT_NOTE
    const at = u64(o + 0x18);
    const namesz = v.getUint32(at, true), descsz = v.getUint32(at + 4, true), type = v.getUint32(at + 8, true);
    if (type === 3 && namesz === 4 && v.getUint32(at + 12, false) === 0x474e5500) {
      buildId = new Uint8Array(0x20);
      buildId.set(elf.subarray(at + 16, at + 16 + Math.min(descsz, 0x20)));
    }
  }

  const imageSize = Math.max(...segments.map((s) => s.vaddr + s.size));
  const out = new Uint8Array(nacp ? Math.max(imageSize, size) : imageSize);
  for (const s of segments) out.set(s.data, s.vaddr);
  const h = new DataView(out.buffer);
  out.set([0x4e, 0x52, 0x4f, 0x30], 0x10); // NRO0
  h.setUint32(0x14, 0, true);
  h.setUint32(0x18, size, true);
  h.setUint32(0x1c, 0, true);
  segments.forEach((s, i) => { h.setUint32(0x20 + i * 8, s.vaddr, true); h.setUint32(0x24 + i * 8, s.size, true); });
  h.setUint32(0x38, bss, true);
  h.setUint32(0x3c, 0, true);
  out.set(buildId, 0x40);
  out.fill(0, 0x60, 0x80);
  if (!nacp) return out;

  const nro = new Uint8Array(size + 0x38 + icon.length + nacp.length);
  nro.set(out.subarray(0, size));
  const a = new DataView(nro.buffer, size);
  nro.set([0x41, 0x53, 0x45, 0x54], size); // ASET
  a.setUint32(4, 0, true);
  a.setBigUint64(8, BigInt(icon.length ? 0x38 : 0), true);
  a.setBigUint64(16, BigInt(icon.length), true);
  a.setBigUint64(24, BigInt(0x38 + icon.length), true);
  a.setBigUint64(32, BigInt(nacp.length), true);
  nro.set(icon, size + 0x38);
  nro.set(nacp, size + 0x38 + icon.length);
  return nro;
}
