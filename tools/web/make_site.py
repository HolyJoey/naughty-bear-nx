"""Puts the builder website together in work/site-dist: the page and its scripts, and what the page downloads.

    python3 tools/web/make_site.py <optimised code>

<optimised code> is app/generated of a clean run of the recompiler and tools/post_codegen.py (build_pack.py --keep leaves
one in naughty-bear-build/source); the recompiler's own output, to compare it with, is made here.
The downloads, gzip (the page unpacks them with DecompressionStream):
  kit.tar.gz      the kit (tools/builder/make_kit.py) without what only the scripts use, and Clang's own headers under
                  clang-include/
  llvm.wasm.gz    Clang and lld in WebAssembly (tools/web/build-clang.sh)
  code.patch.gz   from the recompiled code to the optimised (tools/builder/patch_make.cpp)
and as they are: recompiler/ (tools/web/build-recompiler.sh) and shaders/ (tools/web/shader-tools.sh).
No game content: the page takes the game from the player's own files.
"""

import gzip
import io
import json
import pathlib
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
WORK = ROOT / "work"
KIT = WORK / "kit"
OUT = WORK / "site-dist"
LLVM = WORK / "llvm-wasm/nb-build"
SKIP = {"llvm", "node", "scripts", "recompiler", "shaders"}  # the scripts' own, or served as they are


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
        if rel.parts[0] in SKIP or path.suffix in (".zip", ".xz", ".part") or rel.parts[:2] == ("source", "tools") or rel.parts[:3] == ("source", "sdk", "src"):
            continue
        info = tarfile.TarInfo(f"{prefix}{rel.as_posix()}")
        info.size = path.stat().st_size
        info.mode = 0o644
        info.mtime = 0
        with path.open("rb") as f:
            tar.addfile(info, f)


def make_patch(optimised, folder):
    """The recompiler's output again, and the patch from it to the optimised code"""
    xex = optimised.parent / "assets/default.xex"
    project = folder / "raw"
    shutil.copytree(KIT / "source/app/config", project / "app/config")
    for f in (KIT / "source/app").glob("*.toml"):
        shutil.copy2(f, project / "app" / f.name)
    (project / "app/assets").mkdir()
    shutil.copyfile(xex, project / "app/assets/default.xex")
    subprocess.run(["node", "--no-warnings", KIT / "scripts/recompile.mjs", KIT / "recompiler/recompiler.mjs", KIT / "scripts/lib",
                    KIT / "shaders", project], check=True)
    result, clean = folder / "code.patch", folder / "optimised"
    shutil.copytree(optimised, clean)
    (clean / "renut_register.cpp").write_bytes((project / "app/generated/renut_register.cpp").read_bytes())  # the page makes its own
    subprocess.run([sys.executable, ROOT / "tools/builder/patch_words.py", folder / "words.txt"], check=True)
    # Made by the tools in the copies: a copy's checksum of the code it was made from (a number, nothing of the code), and its own variables
    made = set()
    for copy in (clean / "hot").glob("*.h"):
        text = copy.read_text(encoding="utf-8")
        made.update(re.findall(r"^inline constexpr uint64_t kCodeHash = (0x[0-9A-F]{1,16}ull);$", text, re.M))
        made.update(re.findall(r"\brex_gw_s\d+_\d+_\d+\b", text))
    with (folder / "words.txt").open("a") as words:
        words.write("".join(w + "\n" for w in sorted(made | {"nRexKeptCall"})))  # the last: a name of ours behind a \\n in a string
    maker = folder / "patch_make"
    subprocess.run(["g++", "-O2", "-std=c++20", "-o", maker, ROOT / "tools/builder/patch_make.cpp"], check=True)
    image = project / "out/renut_image.bin"
    subprocess.run([maker, project / "app/generated", clean, image, folder / "words.txt", result], check=True)
    subprocess.run(["node", ROOT / "tools/web/patch-test.mjs", result, project / "app/generated", image, clean], check=True)
    return result.read_bytes()


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    if not (KIT / "kit.json").exists() or not (LLVM / "bin/llvm").exists():
        raise SystemExit("make the kit (tools/builder/make_kit.py) and tools/web/build-clang.sh first")
    shutil.rmtree(OUT, ignore_errors=True)
    (OUT / "assets").mkdir(parents=True)
    shutil.copytree(ROOT / "site/fonts", OUT / "fonts")
    shutil.copytree(ROOT / "site/lib", OUT / "lib")
    shutil.copytree(KIT / "shaders", OUT / "shaders")
    for name in ("glsl_worker.js", "uam_worker.js"):
        shutil.copy2(WORK / "shader-tools" / name, OUT / "shaders" / name)
    shutil.copytree(KIT / "recompiler", OUT / "recompiler")
    for f in (ROOT / "site").iterdir():
        if f.is_file() and f.suffix in (".html", ".mjs", ".js", ".css", ".svg"):
            shutil.copy2(f, OUT / f.name)
    for name in ("LICENSE", "THIRD_PARTY_NOTICES.md"):
        shutil.copy2(ROOT / name, OUT / name)

    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode="w", format=tarfile.USTAR_FORMAT) as tar:
        add_tree(tar, KIT, "kit/")
        add_tree(tar, LLVM / "usr/include", "clang-include/")
    with tempfile.TemporaryDirectory(dir=WORK) as folder:
        patch = make_patch(pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(folder))
    sizes = {}
    for name, data in (("kit.tar.gz", raw.getvalue()), ("llvm.wasm.gz", (LLVM / "bin/llvm").read_bytes()), ("code.patch.gz", patch)):
        packed = gz(data)
        (OUT / "assets" / name).write_bytes(packed)
        sizes[name] = {"size": len(packed), "unpacked": len(data)}
        print(f"{name}: {len(packed) / 1e6:.1f} MB ({len(data) / 1e6:.1f} MB unpacked)")
    info = json.loads((KIT / "kit.json").read_text())
    (OUT / "assets/manifest.json").write_text(json.dumps({"kit": info, "files": sizes}, indent=1))
    print(f"{OUT}: {sum(f.stat().st_size for f in OUT.rglob('*') if f.is_file()) / 1e6:.0f} MB")


if __name__ == "__main__":
    main()
