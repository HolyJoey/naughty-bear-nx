// The game's shader containers in a file's bytes: the rules of tools/renut_shader_dump.py's find_shader_headers, at any
// byte. A container starts with 0x102A11xx (low bit 1: a vertex shader), then the sizes of its header and of its code.
export function findShaders(data) {
  const view = new DataView(data.buffer, data.byteOffset, data.byteLength), found = [];
  for (let at = data.indexOf(0x10); at >= 0; at = data.indexOf(0x10, at + 1)) {
    if (data[at + 1] !== 0x2A || data[at + 2] !== 0x11 || at + 0x24 > data.length) continue;
    const head = view.getUint32(at + 4), code = view.getUint32(at + 8);
    if (head < 0x24 || head >= 0x10000 || !code || code >= 0x100000 || at + head + code > data.length) continue;
    const constants = view.getUint32(at + 0x10), definitions = view.getUint32(at + 0x14), shader = view.getUint32(at + 0x18);
    if (constants >= head || definitions >= head || shader < 0x24 || shader >= head - 8) continue;
    if (view.getUint32(at + shader) + view.getUint32(at + shader + 4) !== code) continue;
    found.push(data.subarray(at, at + head + code));
  }
  return found;
}

// Every different one of many files: add(bytes) for each, then all() in the order of their bytes' SHA-256
export class ShaderSet {
  #byHash = new Map();

  async add(data) {
    for (const s of findShaders(data)) {
      const digest = new Uint8Array(await crypto.subtle.digest('SHA-256', s));
      const key = Array.from(digest, (b) => b.toString(16).padStart(2, '0')).join('');
      if (!this.#byHash.has(key)) this.#byHash.set(key, s.slice());
    }
  }

  get size() { return this.#byHash.size; }

  all() { return [...this.#byHash].sort(([a], [b]) => (a < b ? -1 : 1)).map(([sha256, bytes]) => ({ sha256, bytes })); }
}
