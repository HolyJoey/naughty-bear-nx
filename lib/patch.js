// Puts the optimised code together from the player's own: the recompiler's output, the image of the game's program and
// the patch of tools/builder/patch_make.cpp, whose format this reads.
//   applyPatch(patch, raw: Map(name -> bytes), image) gives Map(name -> bytes)
const NEAR = 0, FAR = 1, WORD = 2, VALUE = 3, ADDRESS = 4, DIGITS = 5, NUMBER = 6, HALF = 7;
const BASE = 0x82000000, WINDOW = 16;

export function applyPatch(patch, raw, image) {
  const text = new TextDecoder(), encoder = new TextEncoder();
  if (text.decode(patch.subarray(0, 8)) !== 'NBPATCH1') throw new Error('not a patch');
  let at = 8;
  const number = () => {
    let value = 0, scale = 1;
    for (;;) {
      if (at >= patch.length) throw new Error('the patch is cut short');
      const byte = patch[at++];
      value += (byte & 127) * scale;
      if (byte < 128) return value;
      scale *= 128;
    }
  };
  const bytes = () => { const n = number(); at += n; return patch.subarray(at - n, at); };
  const words = Array.from({ length: number() }, bytes);
  const parts = Array.from({ length: number() }, () => {
    const name = text.decode(bytes()), data = raw.get(name);
    if (!data) throw new Error(`the recompiler made no ${name}`);
    return data;
  });
  const start = at, sizes = [];
  // the results' sizes first: one buffer for all, since copies come from the results too
  const files = number();
  const before = parts.reduce((n, p) => n + p.length, 0);
  const skim = () => { const name = text.decode(bytes()), size = number(), count = number(); return { name, size, count }; };
  const tail = at;
  let total = before;
  for (let f = 0; f < files; f++) {
    const file = skim();
    total += file.size;
    sizes.push(file);
    for (let i = 0; i < file.count; i++) { const op = number() % 8; if (op === NEAR || op === FAR) number(); }
  }
  const all = new Uint8Array(total);
  let to = 0;
  for (const part of parts) { all.set(part, to); to += part.length; }
  const view = new DataView(image.buffer, image.byteOffset, image.byteLength);
  const hex = (value, digits) => value.toString(16).toUpperCase().padStart(digits, '0');
  const out = new Map();
  at = tail;
  for (let f = 0; f < files; f++) {
    const { name, size, count } = skim(), begin = to;
    let last = 0;
    for (let i = 0; i < count; i++) {
      const head = number(), op = head % 8, n = Math.floor(head / 8);
      if (op === NEAR || op === FAR) {
        let from = number();
        if (op === NEAR) from = last + (from % 2 ? -(from + 1) / 2 : from / 2);
        if (from < 0 || from >= to || to + n > begin + size) throw new Error('the patch does not fit');
        if (from + n <= to) all.copyWithin(to, from, from + n);
        else for (let k = 0; k < n; k++) all[to + k] = all[from + k];
        to += n;
        if (op === NEAR || n >= WINDOW) last = from + n;
        continue;
      }
      const word = op === WORD ? words[n] : encoder.encode(
        op === VALUE ? `0x${hex(view.getUint32(n), 8)}` : op === ADDRESS ? `0x${hex(BASE + n, 8)}`
          : op === DIGITS ? hex(BASE + n, 8) : op === NUMBER ? hex(view.getUint32(n), 8) : hex(view.getUint16(n), 4));
      all.set(word, to);
      to += word.length;
    }
    if (to !== begin + size) throw new Error(`${name} came out wrong`);
    out.set(name, all.subarray(begin, to));
  }
  return out;
}
