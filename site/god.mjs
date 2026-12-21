// Reads an Xbox 360 Games on Demand package (SVOD: a header file and data files Data0000, Data0001, ...) holding an
// XDVDFS (GDFX) file system. Works on anything that can read byte ranges: browser File objects, or Node file handles.
//
//   const god = await openGoD(header, dataFiles)   // header: Uint8Array; dataFiles: [{ size, read(offset, length) }]
//   for (const entry of god.entries) ...           // { path, size, directory }
//   for await (const chunk of god.readFile(entry)) ...
//
// Format: the package header is big endian; at 0x379 its SVOD descriptor, after it the data file count. The data files
// hold 0x800 byte blocks with hash blocks between them; the file system inside is little endian, with each folder a
// binary tree of entries.

const BLOCK = 0x800;
const HASH_BLOCK = 0x1000;
const BLOCKS_PER_L0 = 0x198;
const L0_PER_L1 = 0xa1c4;
const BLOCKS_PER_FILE = 0x14388;
const MAX_FILE = 0xa290000;
const MAGIC = 'MICROSOFT*XBOX*MEDIA';

const text = (bytes, start, length) => String.fromCharCode(...bytes.subarray(start, start + length));
const u24le = (b, o) => b[o] | (b[o + 1] << 8) | (b[o + 2] << 16);
const u32be = (b, o) => ((b[o] << 24) >>> 0) + (b[o + 1] << 16) + (b[o + 2] << 8) + b[o + 3];

export class GoDError extends Error {}

export async function openGoD(header, dataFiles) {
  const magic = text(header, 0, 4);
  if (magic !== 'LIVE' && magic !== 'PIRS' && magic !== 'CON ') {
    throw new GoDError('This is not an Xbox 360 package (no LIVE, PIRS or CON at its start).');
  }
  const volumeType = u32be(header, 0x3a9);
  if (volumeType !== 1) throw new GoDError('This package is not a Games on Demand package (SVOD).');
  const titleId = u32be(header, 0x360).toString(16).toUpperCase().padStart(8, '0');
  const features = header[0x379 + 0x18];
  const startBlock = u24le(header, 0x379 + 0x1c);
  const fileCount = u32be(header, 0x39d);
  if (dataFiles.length < fileCount) {
    throw new GoDError(`The package has ${fileCount} data files, ${dataFiles.length} were given.`);
  }

  // Where the file system starts, by layout.
  const first = await dataFiles[0].read(0, 0x12000 + MAGIC.length);
  const has = (offset, m) => first.length >= offset + m.length && text(first, offset, m.length) === m;
  let magicOffset, enhanced = false, singleBase = null;
  if (features & 0x40) {
    if (!has(0x2000, MAGIC)) throw new GoDError('The package has no file system where its header says.');
    magicOffset = 0x2000;
    enhanced = true;
  } else if (has(0x12000, MAGIC)) {
    magicOffset = 0x12000;
  } else if (has(0xd000, MAGIC)) {
    magicOffset = 0xd000;
    if (fileCount === 1) singleBase = 0xb000;
  } else {
    throw new GoDError('No file system found in Data0000.');
  }

  const locate = (block) => {
    if (block < startBlock * 2) return null;
    let trueBlock = block - startBlock * 2 + (enhanced ? 2 : 0);
    const fileBlock = trueBlock % BLOCKS_PER_FILE;
    let file = Math.floor(trueBlock / BLOCKS_PER_FILE);
    const l0 = Math.floor(fileBlock / BLOCKS_PER_L0) + 1;
    const l1 = Math.floor(l0 / L0_PER_L1) + 1;
    let offset = (l0 + l1) * HASH_BLOCK + (singleBase ?? 0);
    let address = fileBlock * BLOCK + offset;
    if (address >= MAX_FILE) {
      file += 1;
      address = (address % MAX_FILE) + 0x2000;
    }
    return file < fileCount ? { file, offset: address } : null;
  };

  const root = await dataFiles[0].read(magicOffset + 0x14, 8);
  const rootBlock = root[0] | (root[1] << 8) | (root[2] << 16) | (root[3] << 24);
  const rootSize = (root[4] | (root[5] << 8) | (root[6] << 16) | (root[7] << 24)) >>> 0;

  // Folders are read whole, block by block, then walked as binary trees of entries.
  const readFolder = async (block, size) => {
    const out = new Uint8Array(Math.ceil(size / BLOCK) * BLOCK);
    for (let i = 0; i * BLOCK < size; i++) {
      const where = locate(block + i);
      if (!where) throw new GoDError(`Folder block ${block + i} is outside the data files.`);
      out.set(await dataFiles[where.file].read(where.offset, BLOCK), i * BLOCK);
    }
    return out;
  };
  const entries = [];
  const walk = async (block, size, prefix) => {
    if (!size) return;
    const data = await readFolder(block, size);
    const seen = new Set();
    const visit = async (ordinal) => {
      const at = ordinal * 4;
      if (seen.has(at) || at + 14 > data.length) throw new GoDError('A folder of the package is damaged.');
      seen.add(at);
      const left = data[at] | (data[at + 1] << 8);
      const right = data[at + 2] | (data[at + 3] << 8);
      const dataBlock = (data[at + 4] | (data[at + 5] << 8) | (data[at + 6] << 16) | (data[at + 7] << 24)) >>> 0;
      const length = (data[at + 8] | (data[at + 9] << 8) | (data[at + 10] << 16) | (data[at + 11] << 24)) >>> 0;
      const attributes = data[at + 12];
      const name = text(data, at + 14, data[at + 13]);
      if (left) await visit(left);
      const path = prefix + name;
      const directory = (attributes & 0x10) !== 0;
      entries.push({ path, size: directory ? 0 : length, directory, block: dataBlock });
      if (directory) await walk(dataBlock, length, path + '/');
      if (right) await visit(right);
    };
    await visit(0);
  };
  await walk(rootBlock, rootSize, '');

  // A file is a run of blocks; consecutive ones in one data file are read together.
  async function* readFile(entry, chunkSize = 8 << 20) {
    let block = entry.block;
    let remaining = entry.size;
    while (remaining > 0) {
      const start = locate(block);
      if (!start) throw new GoDError(`Data of ${entry.path} is outside the data files.`);
      let blocks = 1;
      while (blocks * BLOCK < remaining && blocks * BLOCK < chunkSize) {
        const next = locate(block + blocks);
        if (!next || next.file !== start.file || next.offset !== start.offset + blocks * BLOCK) break;
        blocks++;
      }
      const length = Math.min(blocks * BLOCK, remaining);
      yield await dataFiles[start.file].read(start.offset, length);
      block += blocks;
      remaining -= length;
    }
  }

  return { titleId, fileCount, entries, readFile };
}
