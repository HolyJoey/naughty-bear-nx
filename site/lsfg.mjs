// Is this a Lossless.dll that frame generation can use? What the game itself asks of it (app/src/renut_engine/gpu/backend/
// lsfg_prepare.cpp): LSFG's compute shaders among the file's resources, as SPIR-V (up to Lossless Scaling 3.2.2) or as DXBC (3.3.0).
const RCDATA = 10, SPIRV = 0x07230203, DXBC = 0x43425844;
const DXBC_FIRST = 255, DXBC_COUNT = 48, SPIRV_LEAST = 98;
export const MIN_BYTES = 64 << 10, MAX_BYTES = 64 << 20;

export function isLossless(bytes) {
  if (bytes.length < MIN_BYTES || bytes.length > MAX_BYTES) return false;
  try {
    return hasShaders(new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength));
  } catch (e) {
    if (e instanceof RangeError) return false; // cut short, or no such file at all
    throw e;
  }
}

function hasShaders(d) {
  const u16 = (o) => d.getUint16(o, true), u32 = (o) => d.getUint32(o, true);
  if (u16(0) !== 0x5a4d) return false; // MZ
  const pe = u32(0x3c);
  if (u32(pe) !== 0x4550) return false; // PE
  const optional = pe + 24, kind = u16(optional);
  if (kind !== 0x10b && kind !== 0x20b) return false;
  const rva = u32(optional + (kind === 0x10b ? 96 : 112) + 16);
  const sections = optional + u16(pe + 20);
  let base = -1;
  for (let i = 0; i < u16(pe + 6) && base < 0; i++) {
    const s = sections + 40 * i, at = u32(s + 12);
    if (rva && rva >= at && rva < at + Math.max(u32(s + 8), u32(s + 16))) base = u32(s + 20) + rva - at;
  }
  if (base < 0) return false;
  // The resources: type, then number, then language. Entries with a name come first and are not ours.
  const entries = function* (offset) {
    const named = u16(base + offset + 12), numbered = u16(base + offset + 14);
    for (let i = named; i < named + numbered; i++) yield [u32(base + offset + 16 + 8 * i), u32(base + offset + 20 + 8 * i)];
  };
  const below = (child) => (child >>> 31 ? child & 0x7fffffff : null);
  const magic = new Map();
  for (const [type, numbers] of entries(0)) {
    if (type !== RCDATA || below(numbers) === null) continue;
    for (const [id, languages] of entries(below(numbers))) {
      if (below(languages) === null) continue;
      for (const [, data] of entries(below(languages))) {
        const at = base + u32(base + data) - rva;
        if (u32(base + data + 4) >= 4) magic.set(id, u32(at));
        break;
      }
    }
  }
  const spirv = [...magic].filter(([, m]) => m === SPIRV).map(([id]) => id).sort((a, b) => a - b);
  if (spirv.length) return spirv.length >= SPIRV_LEAST && spirv.length % 2 === 0 && spirv.at(-1) - spirv[0] === spirv.length - 1;
  for (let i = 0; i < DXBC_COUNT; i++) if (magic.get(DXBC_FIRST + i) !== DXBC) return false;
  return true;
}
