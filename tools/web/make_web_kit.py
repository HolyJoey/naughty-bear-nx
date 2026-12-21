"""Puts the builder website together in work/site-dist: the page and its scripts, and what the page downloads.

    python3 tools/web/make_web_kit.py

The downloads, all gzip (the page unpacks them with DecompressionStream):
  kit.tar.gz            the kit the release's builder uses (headers, libraries, linker script, the port's game code),
                        without the recompiler, plus Clang's own headers under clang-include/
  llvm.wasm.gz          Clang and lld in WebAssembly (tools/web/build-clang.sh)
  rexglue-lite.wasm.gz  the recompiler in WebAssembly (tools/web/build-rexglue-lite.sh)
No game content: the kit is made from the port's code; the game comes from the player's own files, in the page.
"""

import gzip
import io
import json
import pathlib
import shutil
import tarfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
WORK = ROOT / "work"
KIT = WORK / "kit"
OUT = WORK / "site-dist"
LLVM = WORK / "wasm/src/yowasp-clang/nb-build"
LITE = WORK / "lite-wasm/rexglue-lite"
SKIP = {"rexglue", "tools"}  # the native recompiler the scripts download


def gz(data):
    # mtime 0: the same input gives the same file
    out = io.BytesIO()
    with gzip.GzipFile(fileobj=out, mode="wb", compresslevel=9, mtime=0) as f:
        f.write(data)
    return out.getvalue()


def add_tree(tar, folder, prefix):
    for path in sorted(folder.rglob("*")):
        if not path.is_file():
            continue
        rel = path.relative_to(folder)
        if rel.parts[0] in SKIP or path.suffix in (".zip", ".xz", ".part"):
            continue
        info = tarfile.TarInfo(f"{prefix}{rel.as_posix()}")
        info.size = path.stat().st_size
        info.mode = 0o644
        info.mtime = 0
        with path.open("rb") as f:
            tar.addfile(info, f)


def main():
    if not (KIT / "kit.json").exists():
        raise SystemExit("no kit: run tools/builder/make_kit.py first")
    if not (LLVM / "bin/llvm").exists() or not LITE.exists():
        raise SystemExit("build tools/web/build-clang.sh and tools/web/build-rexglue-lite.sh first")
    shutil.rmtree(OUT, ignore_errors=True)
    (OUT / "assets").mkdir(parents=True)
    shutil.copytree(ROOT / "LICENSES", OUT / "LICENSES")
    shutil.copytree(ROOT / "site/fonts", OUT / "fonts")
    for f in (ROOT / "site").iterdir():
        if f.is_file() and f.suffix in (".html", ".mjs", ".js", ".css", ".svg"):
            shutil.copy2(f, OUT / f.name)

    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode="w", format=tarfile.USTAR_FORMAT) as tar:
        add_tree(tar, KIT, "kit/")
        add_tree(tar, LLVM / "usr/include", "clang-include/")
    sizes = {}
    for name, data in (("kit.tar.gz", raw.getvalue()), ("llvm.wasm.gz", (LLVM / "bin/llvm").read_bytes()),
                       ("rexglue-lite.wasm.gz", LITE.read_bytes())):
        packed = gz(data)
        (OUT / "assets" / name).write_bytes(packed)
        sizes[name] = {"size": len(packed), "unpacked": len(data)}
        print(f"{name}: {len(packed) / 1e6:.1f} MB ({len(data) / 1e6:.1f} MB unpacked)")
    info = json.loads((KIT / "kit.json").read_text())
    (OUT / "assets/manifest.json").write_text(json.dumps({"kit": info, "files": sizes}, indent=1))


if __name__ == "__main__":
    main()
