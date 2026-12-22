// The game's program as C++, by the base's recompiler in WebAssembly (tools/web/recompiler). For the page and for Node.
//
//   recompile(createRecompiler, { project, xex, image })
//     project   { 'app/renut_manifest.toml': bytes, ... }: the manifest and the settings it names
//     xex       default.xex; image: the same decrypted and unpacked
//   gives { files: Map(name -> bytes) of app/generated, image: the image with the kernel's addresses filled in, which the
//   tools after the recompiler read (out/renut_image.bin) }
export async function recompile(createRecompiler, { project, xex, image, log = () => {} }) {
  const errors = [];
  const m = await createRecompiler({
    // read when the program starts, so it has to be there before
    preRun: [(module) => { module.ENV.REXGLUE_DUMP_IMAGE = '/build/out/renut_image.bin'; }],
    print: log, printErr: (line) => { errors.push(line); if (errors.length > 50) errors.shift(); },
  });
  const { FS } = m;
  const put = (path, bytes) => {
    FS.mkdirTree(path.slice(0, path.lastIndexOf('/')));
    FS.writeFile(path, bytes, { canOwn: false });
  };
  for (const [name, bytes] of Object.entries(project)) put(`/build/${name}`, bytes);
  put('/build/app/assets/default.xex', xex);
  put('/build/app/assets/default.xex.image', image);
  FS.mkdirTree('/build/out');
  FS.chdir('/build/app');
  const code = m.callMain(['renut_manifest.toml']);
  if (code) throw new Error(`the recompiler failed (${code}):\n${errors.slice(-8).join('\n')}`);
  const files = new Map(), folder = '/build/app/generated';
  const walk = (at) => {
    for (const name of FS.readdir(at)) {
      if (name === '.' || name === '..') continue;
      const path = `${at}/${name}`;
      if (FS.isDir(FS.stat(path).mode)) walk(path);
      else { files.set(path.slice(folder.length + 1), FS.readFile(path)); FS.unlink(path); }
    }
  };
  walk(folder);
  return { files, image: FS.readFile('/build/out/renut_image.bin') };
}
