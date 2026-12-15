// A static file server for trying the builder page locally: node tools/web/serve.mjs <folder> [port] [/extra=<folder>]
// Supports byte ranges (the browser test reads the game files in pieces). Listens on localhost only.
import { createServer } from 'node:http';
import { createReadStream } from 'node:fs';
import { stat } from 'node:fs/promises';
import { join, normalize, extname } from 'node:path';

const [root, port = '8123', ...mounts] = process.argv.slice(2);
const extra = Object.fromEntries(mounts.map((m) => m.split('=')));
const TYPES = { '.html': 'text/html; charset=utf-8', '.mjs': 'text/javascript', '.js': 'text/javascript', '.json': 'application/json',
  '.wasm': 'application/wasm', '.gz': 'application/gzip', '.css': 'text/css', '.svg': 'image/svg+xml' };

createServer(async (req, res) => {
  let path = decodeURIComponent(new URL(req.url, 'http://x').pathname);
  let base = root;
  for (const [prefix, folder] of Object.entries(extra)) if (path.startsWith(prefix + '/')) { base = folder; path = path.slice(prefix.length); }
  if (path.endsWith('/')) path += 'index.html';
  const file = join(base, normalize(path).replace(/^(\.\.[/\\])+/, ''));
  let s;
  try { s = await stat(file); } catch { res.writeHead(404).end('not found'); return; }
  if (!s.isFile()) { res.writeHead(404).end('not found'); return; }
  const headers = { 'Content-Type': TYPES[extname(file)] || 'application/octet-stream', 'Accept-Ranges': 'bytes', 'Cache-Control': 'no-store' };
  const range = /bytes=(\d+)-(\d*)/.exec(req.headers.range || '');
  if (range) {
    const start = Number(range[1]), end = range[2] ? Number(range[2]) : s.size - 1;
    res.writeHead(206, { ...headers, 'Content-Range': `bytes ${start}-${end}/${s.size}`, 'Content-Length': end - start + 1 });
    createReadStream(file, { start, end }).pipe(res);
  } else {
    res.writeHead(200, { ...headers, 'Content-Length': s.size });
    createReadStream(file).pipe(res);
  }
}).listen(Number(port), '127.0.0.1', () => console.log(`http://127.0.0.1:${port}/`));
