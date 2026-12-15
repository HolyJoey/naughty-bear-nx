// A small WASI (preview 1) for running Clang, lld and the recompiler in a page or a Web Worker, with the files in
// memory. Only what those programs use. One preopened folder: / (fd 3).
//
//   const fs = new MemFS();  fs.writeFile('/a/b.txt', bytes);
//   const code = runWasi(module, { args: ['clang++', ...], env: { PWD: '/work' }, fs, stdout: s => ..., stderr: s => ... });

const E = { SUCCESS: 0, ACCES: 2, BADF: 8, EXIST: 20, INVAL: 28, IO: 29, ISDIR: 31, NOENT: 44, NOSYS: 52, NOTDIR: 54,
  NOTEMPTY: 55, NOTSUP: 58, SPIPE: 70 };
const FILETYPE = { CHAR: 2, DIR: 3, REG: 4 };
const ALL_RIGHTS = 0x1fffffffn;

class Dir {
  constructor() { this.entries = new Map(); this.ino = nextIno++; this.mtime = now(); }
}
class File {
  // A file put in from outside (the kit, the game) has a fixed time: each worker loads its own copy, and Clang's
  // precompiled header checks its headers' times. Writing to a file gives it the time of the write.
  constructor(data = new Uint8Array(0)) { this.data = data; this.size = data.length; this.ino = nextIno++; this.mtime = LOADED; }
  bytes() { return this.data.subarray(0, this.size); }
  reserve(size) {
    if (size <= this.data.length) return;
    const grown = new Uint8Array(Math.max(size, this.data.length * 2, 4096));
    grown.set(this.data.subarray(0, this.size));
    this.data = grown;
  }
}
let nextIno = 1;
const now = () => BigInt(Date.now()) * 1000000n;
const LOADED = 1577836800n * 1000000000n; // 2020-01-01

export class MemFS {
  constructor() { this.root = new Dir(); }

  /** Splits a path into parts, resolving . and .. (never above the root). */
  static parts(path) {
    const out = [];
    for (const p of path.split('/')) {
      if (p === '' || p === '.') continue;
      if (p === '..') out.pop(); else out.push(p);
    }
    return out;
  }
  lookup(path, from = this.root) {
    let node = from;
    for (const p of MemFS.parts(path)) {
      if (!(node instanceof Dir)) return null;
      node = node.entries.get(p);
      if (!node) return null;
    }
    return node;
  }
  mkdirs(path) {
    let node = this.root;
    for (const p of MemFS.parts(path)) {
      let next = node.entries.get(p);
      if (!next) { next = new Dir(); node.entries.set(p, next); }
      if (!(next instanceof Dir)) throw new Error(`${path}: not a folder`);
      node = next;
    }
    return node;
  }
  writeFile(path, data) {
    const parts = MemFS.parts(path);
    const dir = this.mkdirs(parts.slice(0, -1).join('/'));
    const file = new File(data instanceof Uint8Array ? data : new TextEncoder().encode(data));
    dir.entries.set(parts.at(-1), file);
    return file;
  }
  readFile(path) {
    const node = this.lookup(path);
    if (!(node instanceof File)) throw new Error(`${path}: no such file`);
    return node.bytes();
  }
  /** Every file under a folder: [relative path, bytes]. */
  *walk(path, prefix = '') {
    const dir = this.lookup(path);
    if (!(dir instanceof Dir)) return;
    for (const [name, node] of dir.entries) {
      if (node instanceof Dir) yield* this.walk(`${path}/${name}`, `${prefix}${name}/`);
      else yield [prefix + name, node.bytes()];
    }
  }
}

export class WasiExit extends Error {
  constructor(code) { super(`exit ${code}`); this.code = code; }
}

/** Runs a WASI command module to the end. Returns its exit code. */
export function runWasi(module, { args, env = {}, fs, stdout = () => {}, stderr = () => {} }) {
  let memory;
  const view = () => new DataView(memory.buffer);
  const bytes = () => new Uint8Array(memory.buffer);
  const enc = new TextEncoder();
  const dec = new TextDecoder();
  const str = (ptr, len) => dec.decode(bytes().subarray(ptr, ptr + len));
  const argBytes = args.map((a) => enc.encode(a + '\0'));
  const envBytes = Object.entries(env).map(([k, v]) => enc.encode(`${k}=${v}\0`));
  const outText = { 1: stdout, 2: stderr };
  const pending = { 1: '', 2: '' };

  // fd: { node, pos, dir, append }
  const fds = new Map([[3, { node: fs.root, pos: 0, dir: true, preopen: '/' }]]);
  let nextFd = 4;
  const fdOf = (fd) => fds.get(fd);

  const putList = (list, ptrsPtr, bufPtr) => {
    const v = view(), b = bytes();
    for (const item of list) {
      v.setUint32(ptrsPtr, bufPtr, true); ptrsPtr += 4;
      b.set(item, bufPtr); bufPtr += item.length;
    }
    return E.SUCCESS;
  };
  const putSizes = (list, countPtr, sizePtr) => {
    const v = view();
    v.setUint32(countPtr, list.length, true);
    v.setUint32(sizePtr, list.reduce((n, a) => n + a.length, 0), true);
    return E.SUCCESS;
  };
  const filestat = (node, ptr) => {
    const v = view();
    for (let i = 0; i < 64; i += 8) v.setBigUint64(ptr + i, 0n, true);
    v.setBigUint64(ptr + 8, BigInt(node.ino), true);
    v.setUint8(ptr + 16, node instanceof Dir ? FILETYPE.DIR : FILETYPE.REG);
    v.setBigUint64(ptr + 24, 1n, true);
    v.setBigUint64(ptr + 32, BigInt(node instanceof File ? node.size : 0), true);
    v.setBigUint64(ptr + 40, node.mtime, true);
    v.setBigUint64(ptr + 48, node.mtime, true);
    v.setBigUint64(ptr + 56, node.mtime, true);
  };
  // Resolves a path against a folder fd: [parent folder, last name, node or undefined]
  const resolve = (dirfd, path) => {
    const base = fdOf(dirfd);
    if (!base || !(base.node instanceof Dir)) return [null];
    const parts = MemFS.parts(path);
    if (!parts.length) return [base.node, '.', base.node];
    const parent = fs.lookup(parts.slice(0, -1).join('/'), base.node);
    if (!(parent instanceof Dir)) return [null];
    const name = parts.at(-1);
    return [parent, name, parent.entries.get(name)];
  };
  const iovs = (ptr, count) => {
    const v = view(), list = [];
    for (let i = 0; i < count; i++) list.push([v.getUint32(ptr + i * 8, true), v.getUint32(ptr + i * 8 + 4, true)]);
    return list;
  };
  const readInto = (file, pos, list) => {
    let total = 0;
    const b = bytes();
    for (const [ptr, len] of list) {
      const n = Math.max(0, Math.min(len, file.size - pos));
      b.set(file.data.subarray(pos, pos + n), ptr);
      pos += n; total += n;
      if (n < len) break;
    }
    return total;
  };
  const writeFrom = (file, pos, list) => {
    let total = 0;
    for (const [ptr, len] of list) {
      file.reserve(pos + len);
      file.data.set(bytes().subarray(ptr, ptr + len), pos);
      pos += len; total += len;
      if (pos > file.size) file.size = pos;
    }
    file.mtime = now();
    return total;
  };

  const wasi = {
    args_get: (p, b) => putList(argBytes, p, b),
    args_sizes_get: (c, s) => putSizes(argBytes, c, s),
    environ_get: (p, b) => putList(envBytes, p, b),
    environ_sizes_get: (c, s) => putSizes(envBytes, c, s),
    clock_res_get: (id, ptr) => { view().setBigUint64(ptr, 1000n, true); return E.SUCCESS; },
    clock_time_get: (id, precision, ptr) => {
      const t = id === 0 ? now() : BigInt(Math.round(performance.now() * 1e6));
      view().setBigUint64(ptr, t, true);
      return E.SUCCESS;
    },
    fd_advise: () => E.SUCCESS,
    fd_close: (fd) => (fds.delete(fd) ? E.SUCCESS : E.BADF),
    fd_datasync: () => E.SUCCESS,
    fd_sync: () => E.SUCCESS,
    fd_fdstat_get: (fd, ptr) => {
      const v = view();
      let type;
      if (fd <= 2) type = FILETYPE.CHAR;
      else { const f = fdOf(fd); if (!f) return E.BADF; type = f.node instanceof Dir ? FILETYPE.DIR : FILETYPE.REG; }
      v.setUint8(ptr, type);
      v.setUint16(ptr + 2, fdOf(fd)?.append ? 1 : 0, true);
      v.setBigUint64(ptr + 8, ALL_RIGHTS, true);
      v.setBigUint64(ptr + 16, ALL_RIGHTS, true);
      return E.SUCCESS;
    },
    fd_fdstat_set_flags: () => E.SUCCESS,
    fd_filestat_get: (fd, ptr) => {
      if (fd <= 2) { filestat(new File(), ptr); view().setUint8(ptr + 16, FILETYPE.CHAR); return E.SUCCESS; }
      const f = fdOf(fd); if (!f) return E.BADF;
      filestat(f.node, ptr); return E.SUCCESS;
    },
    fd_filestat_set_size: (fd, size) => {
      const f = fdOf(fd); if (!f || !(f.node instanceof File)) return E.BADF;
      const n = Number(size); f.node.reserve(n);
      if (n > f.node.size) f.node.data.fill(0, f.node.size, n);
      f.node.size = n; return E.SUCCESS;
    },
    fd_filestat_set_times: () => E.SUCCESS,
    fd_pread: (fd, iov, count, offset, nreadPtr) => {
      const f = fdOf(fd); if (!f || !(f.node instanceof File)) return E.BADF;
      view().setUint32(nreadPtr, readInto(f.node, Number(offset), iovs(iov, count)), true); return E.SUCCESS;
    },
    fd_pwrite: (fd, iov, count, offset, nPtr) => {
      const f = fdOf(fd); if (!f || !(f.node instanceof File)) return E.BADF;
      view().setUint32(nPtr, writeFrom(f.node, Number(offset), iovs(iov, count)), true); return E.SUCCESS;
    },
    fd_prestat_get: (fd, ptr) => {
      const f = fdOf(fd); if (!f || !f.preopen) return E.BADF;
      view().setUint8(ptr, 0); view().setUint32(ptr + 4, enc.encode(f.preopen).length, true); return E.SUCCESS;
    },
    fd_prestat_dir_name: (fd, ptr, len) => {
      const f = fdOf(fd); if (!f || !f.preopen) return E.BADF;
      bytes().set(enc.encode(f.preopen).subarray(0, len), ptr); return E.SUCCESS;
    },
    fd_read: (fd, iov, count, nreadPtr) => {
      if (fd === 0) { view().setUint32(nreadPtr, 0, true); return E.SUCCESS; }
      const f = fdOf(fd); if (!f) return E.BADF;
      if (!(f.node instanceof File)) return E.ISDIR;
      const n = readInto(f.node, f.pos, iovs(iov, count));
      f.pos += n; view().setUint32(nreadPtr, n, true); return E.SUCCESS;
    },
    fd_write: (fd, iov, count, nPtr) => {
      if (fd === 1 || fd === 2) {
        let total = 0;
        for (const [ptr, len] of iovs(iov, count)) { pending[fd] += dec.decode(bytes().slice(ptr, ptr + len)); total += len; }
        const lines = pending[fd].split('\n'); pending[fd] = lines.pop();
        for (const line of lines) outText[fd](line);
        view().setUint32(nPtr, total, true); return E.SUCCESS;
      }
      const f = fdOf(fd); if (!f) return E.BADF;
      if (!(f.node instanceof File)) return E.ISDIR;
      if (f.append) f.pos = f.node.size;
      const n = writeFrom(f.node, f.pos, iovs(iov, count));
      f.pos += n; view().setUint32(nPtr, n, true); return E.SUCCESS;
    },
    fd_readdir: (fd, buf, bufLen, cookie, usedPtr) => {
      const f = fdOf(fd); if (!f) return E.BADF;
      if (!(f.node instanceof Dir)) return E.NOTDIR;
      const list = [['.', f.node], ['..', f.node], ...f.node.entries];
      let used = 0;
      const b = bytes(), v = view();
      for (let i = Number(cookie); i < list.length; i++) {
        const [name, node] = list[i];
        const nameBytes = enc.encode(name);
        const entry = new Uint8Array(24 + nameBytes.length);
        const ev = new DataView(entry.buffer);
        ev.setBigUint64(0, BigInt(i + 1), true);
        ev.setBigUint64(8, BigInt(node.ino), true);
        ev.setUint32(16, nameBytes.length, true);
        ev.setUint8(20, node instanceof Dir ? FILETYPE.DIR : FILETYPE.REG);
        entry.set(nameBytes, 24);
        const n = Math.min(entry.length, bufLen - used);
        b.set(entry.subarray(0, n), buf + used);
        used += n;
        if (used >= bufLen) break;
      }
      v.setUint32(usedPtr, used, true); return E.SUCCESS;
    },
    fd_renumber: (from, to) => {
      const f = fdOf(from); if (!f) return E.BADF;
      fds.set(to, f); fds.delete(from); return E.SUCCESS;
    },
    fd_seek: (fd, offset, whence, ptr) => {
      const f = fdOf(fd); if (!f) return fd <= 2 ? E.SPIPE : E.BADF;
      const size = f.node instanceof File ? f.node.size : 0;
      const pos = Number(offset) + (whence === 0 ? 0 : whence === 1 ? f.pos : size);
      if (pos < 0) return E.INVAL;
      f.pos = pos; view().setBigUint64(ptr, BigInt(pos), true); return E.SUCCESS;
    },
    fd_tell: (fd, ptr) => {
      const f = fdOf(fd); if (!f) return E.BADF;
      view().setBigUint64(ptr, BigInt(f.pos), true); return E.SUCCESS;
    },
    path_create_directory: (dirfd, p, l) => {
      const [parent, name, node] = resolve(dirfd, str(p, l));
      if (!parent) return E.NOENT;
      if (node) return E.EXIST;
      parent.entries.set(name, new Dir()); return E.SUCCESS;
    },
    path_filestat_get: (dirfd, flags, p, l, ptr) => {
      const [parent, , node] = resolve(dirfd, str(p, l));
      if (!parent) return E.NOENT;
      if (!node) return E.NOENT;
      filestat(node, ptr); return E.SUCCESS;
    },
    path_filestat_set_times: () => E.SUCCESS,
    path_link: () => E.NOTSUP,
    path_symlink: () => E.NOTSUP,
    path_readlink: () => E.INVAL,
    path_open: (dirfd, dirflags, p, l, oflags, rightsBase, rightsInh, fdflags, fdPtr) => {
      const path = str(p, l);
      const [parent, name, found] = resolve(dirfd, path);
      if (!parent) return E.NOENT;
      let node = found;
      if (!node) {
        if (!(oflags & 1)) return E.NOENT;
        node = new File(); node.mtime = now(); parent.entries.set(name, node);
      } else if (oflags & 4) return E.EXIST;
      if ((oflags & 2) && !(node instanceof Dir)) return E.NOTDIR;
      if ((oflags & 8) && node instanceof File) { node.size = 0; node.mtime = now(); }
      const fd = nextFd++;
      fds.set(fd, { node, pos: 0, append: (fdflags & 1) !== 0 });
      view().setUint32(fdPtr, fd, true); return E.SUCCESS;
    },
    path_remove_directory: (dirfd, p, l) => {
      const [parent, name, node] = resolve(dirfd, str(p, l));
      if (!node) return E.NOENT;
      if (!(node instanceof Dir)) return E.NOTDIR;
      if (node.entries.size) return E.NOTEMPTY;
      parent.entries.delete(name); return E.SUCCESS;
    },
    path_rename: (fd1, p1, l1, fd2, p2, l2) => {
      const [from, fromName, node] = resolve(fd1, str(p1, l1));
      const [to, toName, existing] = resolve(fd2, str(p2, l2));
      if (!node || !to) return E.NOENT;
      if (existing instanceof Dir && existing.entries.size) return E.NOTEMPTY;
      from.entries.delete(fromName); to.entries.set(toName, node); return E.SUCCESS;
    },
    path_unlink_file: (dirfd, p, l) => {
      const [parent, name, node] = resolve(dirfd, str(p, l));
      if (!node) return E.NOENT;
      if (node instanceof Dir) return E.ISDIR;
      parent.entries.delete(name); return E.SUCCESS;
    },
    poll_oneoff: (inPtr, outPtr, count, neventsPtr) => {
      // Only sleeps reach here: report every subscription as done at once.
      const v = view();
      for (let i = 0; i < count; i++) {
        const userdata = v.getBigUint64(inPtr + i * 48, true);
        const type = v.getUint8(inPtr + i * 48 + 8);
        v.setBigUint64(outPtr + i * 32, userdata, true);
        v.setUint16(outPtr + i * 32 + 8, 0, true);
        v.setUint8(outPtr + i * 32 + 10, type);
      }
      v.setUint32(neventsPtr, count, true); return E.SUCCESS;
    },
    proc_exit: (code) => { throw new WasiExit(code); },
    proc_raise: () => E.NOSYS,
    sched_yield: () => E.SUCCESS,
    random_get: (ptr, len) => {
      for (let o = 0; o < len; o += 65536) crypto.getRandomValues(bytes().subarray(ptr + o, ptr + Math.min(len, o + 65536)));
      return E.SUCCESS;
    },
    sock_accept: () => E.NOSYS, sock_recv: () => E.NOSYS, sock_send: () => E.NOSYS, sock_shutdown: () => E.NOSYS,
  };

  const instance = new WebAssembly.Instance(module, { wasi_snapshot_preview1: wasi });
  memory = instance.exports.memory;
  let code = 0;
  try {
    instance.exports._start();
  } catch (e) {
    if (!(e instanceof WasiExit)) throw e;
    code = e.code;
  }
  for (const fd of [1, 2]) if (pending[fd]) outText[fd](pending[fd]);
  return code;
}
