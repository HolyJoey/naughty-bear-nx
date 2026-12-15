"""Makes the builder kit: everything a player's computer needs to build the port from their own copy of the game, apart
from Clang. It goes in the release next to build_pack.py, and holds no game content.

    python3 tools/builder/make_kit.py [kit folder]      (default work/kit)

Needs a finished Switch build in work/build-nx. What is in the kit:
  include/   the headers the recompiled code includes (the runtime's, SIMDe, libnx, the C and C++ libraries)
  lib/       the runtime and the port, compiled (no game code), with libnx, deko3d, the C and C++ libraries
  game/      the recompiler's manifest, and the port's own changes to the game (hooks.cpp, register.cpp)
  tools/     the recompiler for this computer's system
  switch.ld  libnx's linker script, for LLVM's linker
  kit.json   the compiler flags and the link order
"""

import json
import os
import pathlib
import shlex
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
WORK = ROOT / "work"
BUILD = WORK / "build-nx"
DKP = WORK / "devkitpro"
DKA = DKP / "devkitA64"
GCC = next((DKA / "lib/gcc/aarch64-none-elf").iterdir())
KIT = pathlib.Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else WORK / "kit"

# Folders of this computer and where they go in the kit. The first that fits wins.
PLACES = [
    (WORK / "rexglue-nx/include", "include/rex"),
    (WORK / "rexglue-nx/src", "include/rex-src"),
    (WORK / "rexglue-nx", "include/rex-root"),
    (BUILD / "include", "include/build"),
    (WORK / "rexglue-sdk/thirdparty", "include/thirdparty"),
    (DKP / "libnx/include", "include/libnx"),
    (DKA / "aarch64-none-elf/include", "include/sys"),
    (ROOT / "pc", "{game}"),
    (ROOT / "nx", "game"),
]


def place(path):
    path = pathlib.Path(os.path.normpath(path))
    for source, target in PLACES:
        if path == source or source in path.parents:
            return target + "/" + str(path.relative_to(source)) if path != source else target
    return None


def kit_path(path):
    target = place(path)
    if target is None:
        raise SystemExit(f"{path} has no place in the kit")
    return target if target.startswith("{game}") else "{kit}/" + target


def game_command():
    for entry in json.loads((BUILD / "compile_commands.json").read_text()):
        if "/pc/generated/default/naughtybear_recomp." in entry["file"]:
            return entry
    raise SystemExit("no game file in work/build-nx/compile_commands.json")


def main():
    if KIT.exists():
        shutil.rmtree(KIT)
    KIT.mkdir(parents=True)
    entry = game_command()
    args = shlex.split(entry["command"])

    # The flags, with this computer's folders replaced: {kit} and {game} are filled in by build_pack.py
    flags, i = [], 1
    while i < len(args):
        a = args[i]
        if a in ("-o", "-c"):
            i += 2
            continue
        if a == "-Xclang" and args[i + 1] in ("-include-pch", "-include"):
            i += 4
            continue
        if a.startswith(("--sysroot", "--gcc-toolchain", "-ffile-prefix-map", "-Winvalid-pch")):
            i += 1
            continue
        if a == "-isystem":
            flags += [a, kit_path(args[i + 1])]
            i += 2
            continue
        flags.append("-I" + kit_path(a[2:]) if a.startswith("-I") else a)
        i += 1

    # The headers that the game's code and the port's two files include
    sources = [ROOT / "pc/generated/default/naughtybear_pch.h", ROOT / "pc/generated/default/naughtybear_init.cpp",
               pathlib.Path(entry["file"]), ROOT / "nx/src/register.cpp", ROOT / "nx/src/hooks.cpp"]
    headers = set()
    base = [x for x in args if not x.startswith("-Winvalid-pch")]
    clean, j = [], 0
    while j < len(base):
        if base[j] == "-Xclang" and base[j + 1] in ("-include-pch", "-include"):
            j += 4
            continue
        if base[j] in ("-o", "-c"):
            j += 2
            continue
        clean.append(base[j])
        j += 1
    for source in sources:
        extra = ["-x", "c++-header"] if source.suffix == ".h" else []
        out = subprocess.run(clean + extra + ["-M", "-MF", "-", str(source)], cwd=entry["directory"],
                             capture_output=True, text=True, check=True).stdout
        for token in out.replace("\\\n", " ").split()[1:]:
            headers.add(os.path.normpath(os.path.join(entry["directory"], token)))
    copied = 0
    for header in sorted(headers):
        target = place(header)
        if target is None or target.startswith("{game}") or target.startswith("game/"):
            continue  # Clang's own headers, and what the player's recompiler makes
        dest = KIT / target
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(header, dest)
        copied += 1

    # The compiled parts. The modules are linked whole (much of the runtime registers itself at startup).
    lib = KIT / "lib"
    lib.mkdir()
    ninja = subprocess.run(["ninja", "-C", str(BUILD), "-t", "commands", "naughty-bear-nx"], capture_output=True,
                           text=True, check=True).stdout.strip().splitlines()[-1]
    link = shlex.split(ninja.split(" && ")[1])
    whole, rest, objects, mode = [], [], [], None
    for a in link:
        if a == "-Wl,--whole-archive":
            mode = "whole"
        elif a == "-Wl,--no-whole-archive":
            mode = None
        elif a.endswith(".a"):
            path = pathlib.Path(a if os.path.isabs(a) else BUILD / a)
            name = path.name
            shutil.copy2(path, lib / name)
            (whole if mode == "whole" else rest).append(name)
        elif a.endswith((".obj", ".o")) and "/game.dir/" not in a:
            objects.append(BUILD / a)
    # The port's own objects (main, loading screen, menu) in one archive, linked whole
    subprocess.run(["llvm-ar-21", "qc", str(lib / "libport.a")] + [str(o) for o in objects], check=True)
    whole.insert(0, "libport.a")
    system = {"crti.o": GCC / "pic/crti.o", "crtbegin.o": GCC / "pic/crtbegin.o", "crtend.o": GCC / "pic/crtend.o",
              "crtn.o": GCC / "pic/crtn.o", "libgcc.a": GCC / "pic/libgcc.a"}
    for name in ("libstdc++.a", "libm.a", "libc.a", "libsysbase.a"):
        system[name] = DKA / "aarch64-none-elf/lib/pic" / name
    for name, path in system.items():
        shutil.copy2(path, lib / name)

    # libnx's linker script, with what LLVM's linker needs: a TLS segment, and .relr.dyn only for plain RELR
    script = (DKP / "libnx/switch.ld").read_text()
    script = script.replace("\tdyn    PT_DYNAMIC;\n", "\tdyn    PT_DYNAMIC;\n\ttls    PT_TLS;\n")
    script = script.replace(".relr.dyn : { *(.relr.*) } :rodata", ".relr.dyn : { *(.relr.dyn) } :rodata")
    for section in ("*(.tdata .tdata.* .gnu.linkonce.td.*)\n\t\t. = ALIGN(8);\n\t} :data",
                    "*(.tcommon)\n\t\t. = ALIGN(8);\n\t} :data"):
        if section not in script:
            raise SystemExit("libnx's linker script changed; check make_kit.py")
        script = script.replace(section, section + " :tls")
    (KIT / "switch.ld").write_text(script)

    # The game side: the manifest (its paths are set by build_pack.py), the folder the recompiler reads hooks from,
    # and the port's two files that are compiled with the game
    game = KIT / "game"
    (game / "src").mkdir(parents=True)
    shutil.copy2(ROOT / "pc/naughtybear_manifest.toml", game / "naughtybear_manifest.toml")
    for f in (ROOT / "pc/src").glob("*.cpp"):
        if f.name != "main.cpp":
            shutil.copy2(f, game / "src" / f.name)
    for f in ("register.cpp", "hooks.cpp"):
        shutil.copy2(ROOT / "nx/src" / f, game / f)

    # The recompiler, for this computer (Linux). Other systems get theirs from the release builds.
    tools = KIT / "tools/linux-x86_64"
    sdk = WORK / "rexglue-sdk/out/install/linux-amd64"
    (tools / "bin").mkdir(parents=True)
    shutil.copy2(sdk / "bin/rexglue", tools / "bin/rexglue")
    shutil.copytree(sdk / "lib", tools / "lib", ignore=shutil.ignore_patterns("*.a", "cmake", "pkgconfig"))

    shutil.copytree(ROOT / "LICENSES", KIT / "LICENSES")
    clang = int(subprocess.run(["clang++-21", "-dumpversion"], capture_output=True, text=True).stdout.split(".")[0])
    (KIT / "kit.json").write_text(json.dumps({
        "version": 1,
        "clang": clang,
        "flags": flags,
        "whole": whole,
        "rest": rest,
        "start": ["crti.o", "crtbegin.o"],
        "end": ["libstdc++.a", "libm.a", "--start-group", "libgcc.a", "libc.a", "libsysbase.a", "--end-group",
                "crtend.o", "crtn.o"],
        "wrap": ["threadCreate"],
        "name": "Naughty Bear",
        "author": "Artificial Mind & Movement - port by HolyJoey",
        "port_version": "0.1.0",
    }, indent=1))
    size = sum(f.stat().st_size for f in KIT.rglob("*") if f.is_file())
    print(f"kit in {KIT}: {copied} headers, {len(whole) + len(rest)} libraries, {size / 2**20:.0f} MB")


if __name__ == "__main__":
    main()
