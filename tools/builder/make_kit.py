"""Makes the builder kit: everything a player's computer needs to build the port from their own copy of the game, apart
from Clang and Node.js (downloaded by build_pack.py the first time). It goes in the release next to build_pack.py, and holds no game
content.

    python3 tools/builder/make_kit.py <the Switch build's folder> [kit folder]      (default work/kit)

The Switch build is tools/linux/build_switch.sh's with -DBANJO_RENUT_RELEASE_SHADERS=ON (no game shader in the port).
What is in the kit:
  source/    what makes the game's code: the recompiler's manifest and settings (app/), tools/post_codegen.py's tools and
             the port's sources they read
  include/   the headers the game's code includes
  lib/       the port, compiled with devkitA64's GCC (no game code), and the libraries it is linked with
  switch.ld  the build's linker script, for LLVM's linker
  recompiler/  the recompiler, in WebAssembly
  scripts/   what Node runs: unpacking, recompiling, the shaders
  shaders/   the shader translator (JavaScript and WebAssembly)
  game_code.profdata  how often each part of the game's code runs, for Clang (tools/pgo)
  kit.json   the compiler flags and the link order
"""

import json
import os
import pathlib
import re
import shlex
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
BUILD = pathlib.Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else None
KIT = pathlib.Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else ROOT / "work/kit"
DKP = pathlib.Path(os.environ.get("DEVKITPRO", "/opt/devkitpro")).resolve()
DKA = DKP / "devkitA64"
SYS = DKA / "aarch64-none-elf"
CXX = next((SYS / "include/c++").iterdir())
VERSION = "21.1.8"
PROFILE = "tools/builder/game_code.profdata"

# Folders of this computer and where they go in the kit. The first that fits wins.
PLACES = [
    (BUILD, "{kit}/include/build"),
    (ROOT / "app/generated", "{game}/app/generated"),
    (ROOT / "app/src", "{game}/app/src"),
    (ROOT / "app", "{game}/app"),
    (ROOT / "sdk", "{kit}/include/sdk"),
    (DKP, "{kit}/include/devkitpro"),
    (ROOT / PROFILE, "{kit}/game_code.profdata"),
    (ROOT / "tools", "{kit}/include/tools"),
]
# What Clang doesn't know or need, of GCC's flags
GCC_ONLY = {"-mtp=soft", "-mearly-ra=none", "-Wno-psabi", "-Winvalid-pch", "-MD"}
GAME_FILE = re.compile(r"/(renut_recomp\.dir/generated/|src/cpu/banjo_hot_(guest|shard_\d+)\.)")


def stop(text):
    raise SystemExit("make_kit: " + text)


def kit_path(path):
    path = pathlib.Path(os.path.normpath(path))
    for source, target in PLACES:
        if path == source or source in path.parents:
            return target if path == source else f"{target}/{path.relative_to(source)}"
    stop(f"{path} has no place in the kit")


def commands():
    out = subprocess.run(["ninja", "-C", str(BUILD), "-t", "commands", "renut"], capture_output=True, text=True, check=True)
    return out.stdout.splitlines()


def flags_of(command):
    """A compile command's flags for Clang, and the header it includes first"""
    args, flags, first, i = shlex.split(command), [], None, 1
    while i < len(args):
        a = args[i]
        if a in ("-o", "-MT", "-MF", "-c"):
            i += 2
        elif a in ("-include", "-isystem"):
            if a == "-isystem":
                flags += [a, args[i + 1]]
            else:
                first = args[i + 1]
            i += 2
        else:
            if a not in GCC_ONLY and not a.startswith("-ffile-prefix-map="):  # build_pack.py has its own
                flags.append(a)
            i += 1
    return flags, first


def in_kit(flags):
    out = []
    for i, a in enumerate(flags):
        if i and flags[i - 1] in ("-isystem", "-include"):
            out.append(kit_path(a))
        elif a.startswith("-fprofile-use="):
            out.append("-fprofile-use=" + kit_path(a.split("=", 1)[1]))
        else:
            out.append("-I" + kit_path(a[2:]) if a.startswith("-I") else a)
    return out


def copy(source, target):
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, target)


def main():
    if not BUILD or not (BUILD / "build.ninja").exists():
        stop("pass the Switch build's folder")
    cache = (BUILD / "CMakeCache.txt").read_text()
    if "BANJO_RENUT_RELEASE_SHADERS:BOOL=ON" not in cache:
        stop("that build has the game's shaders in it: build with -DBANJO_RENUT_RELEASE_SHADERS=ON")
    shutil.rmtree(KIT, ignore_errors=True)
    KIT.mkdir(parents=True)
    lines = commands()

    # The two kinds of game files: the recompiled code (with its precompiled header's text first) and the hot copies
    base = ["--target=aarch64-none-elf", "-ffixed-x27", "-nostdinc++", "-fno-ident", "-w",
            "-isystem", str(CXX), "-isystem", str(CXX / "aarch64-none-elf"), "-isystem", str(SYS / "include")]
    kinds = {}
    for name, sample in (("code", "renut_recomp.dir/generated/renut_recomp.0.cpp"), ("hot", "src/cpu/banjo_hot_guest.cpp")):
        command = next(x for x in lines if sample in x and " -c " in x)
        flags, first = flags_of(command)
        kinds[name] = base + flags + (["-include", str(ROOT / "app/generated/renut_pch.h")] if first else [])
        # What the game runs most (tools/pgo): Clang makes that faster. pgso: what the recordings didn't reach isn't made small
        # static-func: the hot copies are functions of their own file; its name without a folder, the same on every computer.
        kinds[name] += ["-mllvm", "-static-func-full-module-prefix=false", f"-fprofile-use={ROOT / PROFILE}", "-mllvm", "-pgso=false"]

    # The headers they include, asked from Clang
    hot = sorted((ROOT / "app/src/cpu").glob("banjo_hot_guest.cpp")) + sorted((ROOT / "app/src/cpu").glob("banjo_hot_shard_*.cpp"))
    headers = set()
    for kind, sources in (("code", [ROOT / "app/generated" / f for f in ("renut_recomp.0.cpp", "renut_init.cpp", "renut_register.cpp")]),
                          ("hot", hot)):
        for source in sources:
            out = subprocess.run(["clang++-21"] + kinds[kind] + ["-M", str(source)], cwd=BUILD, capture_output=True, text=True)
            if out.returncode:
                stop(f"{source.name}: {out.stderr[-1500:]}")
            headers.update(os.path.normpath(BUILD / x) for x in out.stdout.replace("\\\n", " ").split()[1:])
    for header in sorted(headers):
        if "/lib/clang/" in header or "/llvm-21/" in header:
            continue  # Clang's own
        target = kit_path(header)
        if target.startswith("{kit}/"):
            copy(header, KIT / target[6:])

    copy(ROOT / PROFILE, KIT / "game_code.profdata")

    # What the recompiler and tools/post_codegen.py read
    listed = subprocess.run(["git", "-C", str(ROOT), "ls-files", "app", "tools", "sdk/include"], capture_output=True, text=True, check=True)
    for name in listed.stdout.splitlines():
        if name.startswith("app/thirdparty/") or name.startswith(("tools/tests/", "tools/web/", "tools/builder/")):
            continue
        copy(ROOT / name, KIT / "source" / name)
    # The steps look in the sdk's own source too: for what it reads of the game's registers, and for what it already does (without it they
    # leave work undone, silently, and the code is not the code that was tested)
    listed = subprocess.run(["git", "-C", str(ROOT), "ls-files", "sdk/src"], capture_output=True, text=True, check=True)
    for name in listed.stdout.splitlines():
        if name.endswith((".c", ".cpp", ".h", ".inc")):
            copy(ROOT / name, KIT / "source" / name)

    # The link: every object that isn't the game's in one archive, linked whole, in the build's order
    link = next(p for p in lines[-1].split(" && ") if " -o renut " in p)
    detail = subprocess.run(link + " -###", shell=True, cwd=BUILD, capture_output=True, text=True).stderr
    args = shlex.split(next(x for x in detail.splitlines() if "collect2" in x))[1:]
    lib, folders, order, objects, names = KIT / "lib", [], [], [], {}
    lib.mkdir()

    def keep(path):
        path = pathlib.Path(os.path.normpath(BUILD / path))
        name = path.name
        while names.get(name, path) != path:
            name = "_" + name
        if name not in names:
            names[name] = path
            shutil.copy2(path, lib / name)
        return "{lib}/" + name

    i = 0
    while i < len(args):
        a = args[i]
        if a in ("-plugin", "-o", "-T"):
            i += 2
            continue
        if a.startswith("-L"):
            folders.append(pathlib.Path(a[2:]))
        elif a.startswith("-l"):
            order.append(keep(next(f / f"lib{a[2:]}.a" for f in folders if (f / f"lib{a[2:]}.a").exists())))
        elif a.startswith("--require-defined="):
            order.append("--undefined=" + a.split("=")[1])
        elif a.startswith(("-plugin-opt", "-Map=", "--sysroot")) or a in ("-X", "--nx-module-name", "--spare-dynamic-tags=0"):
            pass
        elif a.endswith(".obj"):
            if GAME_FILE.search(a):
                if "{game}" not in order:
                    order.append("{game}")
            else:
                if not objects:
                    order += ["--whole-archive", "{lib}/libport.a", "--no-whole-archive"]
                objects.append(str(BUILD / a))
        elif a.endswith((".a", ".o")):
            order.append(keep(a))
        else:
            order.append(a)
        i += 1
    # The tables the program finds by their section's name (the settings, the copies in place, the reads the crash handler lets
    # pass): GNU's linker keeps them, LLVM's drops them unless told
    order[:0] = ["-z", "nostart-stop-gc"]
    subprocess.run(["llvm-ar-21", "qcD", str(lib / "libport.a")] + objects, check=True)

    # The linker script, with what LLVM's linker needs
    script = (BUILD / "switch-hot.ld").read_text()
    for old, new in (("\tdyn    PT_DYNAMIC;\n", "\tdyn    PT_DYNAMIC;\n\ttls    PT_TLS;\n"),
                     (".relr.dyn : { *(.relr.*) } :rodata", ".relr.dyn : { *(.relr.dyn) } :rodata"),
                     ("*(.tdata .tdata.* .gnu.linkonce.td.*)\n\t\t. = ALIGN(8);\n\t} :data", "*(.tdata .tdata.* .gnu.linkonce.td.*)\n\t\t. = ALIGN(8);\n\t} :data :tls"),
                     ("*(.tcommon)\n\t\t. = ALIGN(8);\n\t} :data", "*(.tcommon)\n\t\t. = ALIGN(8);\n\t} :data :tls"),
                     # libnx puts a thread's variables at 64 bytes; lld counts from where the segment starts
                     ("\t.tdata :\n", "\t.tdata ALIGN(64) :\n"),
                     # nothing to store in the file: without it the whole .bss would be
                     (".main.tls ALIGN(MAX(ALIGNOF(.tdata),ALIGNOF(.tbss))) :", ".main.tls ALIGN(MAX(ALIGNOF(.tdata),ALIGNOF(.tbss))) (NOLOAD) :")):
        if script.count(old) != 1:
            stop(f"libnx's linker script changed: {old!r}")
        script = script.replace(old, new)
    (KIT / "switch.ld").write_text(script)

    # The shaders' tools (tools/web/shader-tools.sh) and the port's own part of them
    shader_tools = ROOT / "work/shader-tools"
    if not (shader_tools / "wasm/renut_hlsl.wasm").exists():
        stop("run tools/web/shader-tools.sh first")
    for name in ("lib", "py", "vendor", "LICENSE", "NOTICES.md", "test/glsl_worker_node.mjs", "test/uam_worker_node.mjs", "release/shader_common.h",
                 *(f"wasm/{f}.{e}" for f in ("dxc_web", "spirv_cross", "renut_hlsl", "lzx", "uam", "zstd") for e in ("mjs", "wasm"))):
        source, target = shader_tools / name, KIT / "shaders" / name
        if source.is_dir():
            shutil.copytree(source, target)
        else:
            copy(source, target)
    copy(ROOT / "tools/builder/shader_variants.txt", KIT / "shaders/release/variants.txt")
    shutil.copytree(ROOT / "site/lib", KIT / "scripts/lib")
    for name in ("shaders", "scripts"):
        (KIT / name / "package.json").write_text('{ "type": "module" }\n')

    # The recompiler (tools/web/build-recompiler.sh), and the scripts Node runs
    for name in ("recompiler.mjs", "recompiler.wasm"):
        copy(ROOT / "work/recompiler-web" / name, KIT / "recompiler" / name)
    for name in ("recompile.mjs", "shaders.mjs", "unpack.mjs"):
        copy(ROOT / "tools/builder" / name, KIT / "scripts" / name)
    copy(ROOT / "site/god.mjs", KIT / "scripts/god.mjs")

    meta = (BUILD / "renut_nacp_meta.txt").read_text().split("\n")
    (KIT / "kit.json").write_text(json.dumps({
        "version": 2, "clang": VERSION, "flags": {k: in_kit(v) for k, v in kinds.items()}, "link": order,
        "name": meta[0], "author": meta[1], "port_version": meta[2]}, indent=1) + "\n")
    leaked = [str(p.relative_to(KIT)) for p in KIT.rglob("*") if "generated" in p.parts or p.suffix in (".xex", ".lu")]
    if leaked:
        stop(f"game files in the kit: {leaked[:5]}")
    home = str(pathlib.Path.home()).encode()
    leaked = [str(p.relative_to(KIT)) for p in KIT.rglob("*") if p.is_file() and home in p.read_bytes()]
    if leaked:
        stop(f"this computer's folders are named in {leaked[:5]}")
    size = sum(f.stat().st_size for f in KIT.rglob("*") if f.is_file())
    print(f"kit in {KIT}: {len(headers)} headers, {len(objects)} objects, {len(names)} libraries, {size / 2**20:.0f} MB")


if __name__ == "__main__":
    main()
