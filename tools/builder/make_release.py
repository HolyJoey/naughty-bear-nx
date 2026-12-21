"""Makes the release zip: the build scripts, the builder and its kit. No game content in it.

    python3 tools/builder/make_release.py [version]      (after make_kit.py; default version from kit.json)

Result: work/dist/NaughtyBearNX-<version>.zip, with
  build_pack.sh, build_pack.bat   what the player runs
  builder/                        build_pack.py, nro.py, icon.py and the kit
  LICENSES/, README.txt
"""

import json
import pathlib
import shutil
import sys
import zipfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
KIT = ROOT / "work/kit"

README = """Naughty Bear for the Nintendo Switch {version}
===============================================

This makes the Switch version from YOUR OWN copy of Naughty Bear (Xbox 360). No game content is included.

It works with one exact version of the game: Naughty Bear: Gold Edition, Games on Demand (title ID 464F07D8,
package DDF343D209AAD6A16F93), whose default.xex has the sha256
3ad6b6af31488336e70a7b2846185c5f49b0ff9e22196363a2bdf3049cdb73a9. The build script checks this and stops for any
other copy.

1. Run the build script with your copy of the game: the disc image (.iso), the Games on Demand package, or a
   folder with default.xex in it.
     Windows:                   drag the file onto build_pack.bat, or run: build_pack.bat "C:\\path\\to\\Naughty Bear.iso"
     Linux, macOS, Steam Deck:  sh build_pack.sh "/path/to/Naughty Bear.iso"
   It needs Python 3 and a 64-bit PC or Steam Deck, or an Apple Silicon Mac (Intel Macs are not supported). The
   first build downloads Clang (LLVM, about 2 GB) and the recompiler (rexglue, about 120 MB), once. It takes 5 to 30
   minutes, depending on the computer.
2. Copy the "switch" folder that appears here to the root of your SD card.
3. On the Switch, start it in one of these ways (it needs a game's full memory):
   - Hold R while you start any installed game: the Homebrew Menu opens instead, then pick Naughty Bear.
   - Or start it from a forwarder (a HOME Menu icon that starts the NRO), made with a 39-bit address space.
   Starting it from the Album doesn't work: the Album doesn't give it enough memory.

The port is free software (GPL-3.0): https://github.com/HolyJoey/naughty-bear-nx
LICENSES/ has the licenses of everything the program is built from.
"""


def main():
    info = json.loads((KIT / "kit.json").read_text())
    version = sys.argv[1] if len(sys.argv) > 1 else info["port_version"]
    name = f"NaughtyBearNX-{version}"
    out = ROOT / "work/dist" / name
    if out.exists():
        shutil.rmtree(out)
    builder = out / "builder"
    builder.mkdir(parents=True)
    here = pathlib.Path(__file__).resolve().parent
    for f in ("build_pack.py", "nro.py", "icon.py"):
        shutil.copy2(here / f, builder / f)
    for f in ("build_pack.sh", "build_pack.bat"):
        shutil.copy2(here / f, out / f)
    shutil.copytree(KIT, builder / "kit", ignore=shutil.ignore_patterns("llvm", "rexglue", "*.tar.xz", "*.zip", "*.part"))
    shutil.copytree(ROOT / "LICENSES", out / "LICENSES")
    (out / "README.txt").write_text(README.format(version=version))
    archive = out.parent / (name + ".zip")
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for f in sorted(out.rglob("*")):
            if f.is_file():
                info_ = zipfile.ZipInfo(str(f.relative_to(out.parent)), (2026, 1, 1, 0, 0, 0))
                info_.external_attr = (0o755 if f.suffix in ("", ".sh") and f.stat().st_mode & 0o111 else 0o644) << 16
                info_.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(info_, f.read_bytes())
    print(f"{archive}: {archive.stat().st_size / 2**20:.0f} MB")


if __name__ == "__main__":
    main()
