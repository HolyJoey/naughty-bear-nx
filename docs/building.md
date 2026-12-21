# Building Naughty Bear NX

You need your own copy of the game: the code generator and the shader tools read it. Nothing made from it is
committed (`app/assets`, `app/generated`, `out/`, `app/out/`, `work/` are ignored by git).

The steps below are for 64-bit Linux (Debian, clang 21). The Windows scripts in `tools/` came with the base and
are not tested for this game.

## Tools

- clang and lld 21, CMake 3.25 or newer, Ninja, Python 3 with xxhash, Pillow and numpy (Debian: `python3-xxhash`,
  `python3-pil`, `python3-numpy`), `glslangValidator`, libx11-xcb-dev.
- DXC's Linux build in `app/thirdparty/reblue-XenosRecomp/thirdparty/dxc-bin/` (dxc-linux, libdxcompiler.so,
  libdxil.so, from renderbag/dxc-bin at the commit XenosRecomp pins).
- For the Switch: devkitA64, libnx and deko3d from [devkitPro](https://devkitpro.org). Set `DEVKITPRO` to it.

## Steps

1. **The game.** Make `app/assets` point at the folder that holds your copy's `Default.xex` (see the README for the
   supported copy).
2. **The SDK** (`sdk/`): configure with the `linux-amd64` preset and clang 21, with
   `-DSDL_X11_XSCRNSAVER=OFF -DSDL_X11_XTEST=OFF`, and build it. It gives the code generator.
3. **Code generation:** `tools/linux/codegen.sh`, then `python3 tools/post_codegen.py`.
4. **The PC build:** `tools/linux/build_pc.sh` (it also translates the game's shaders). Run it with
   `tools/linux/run_pc.sh <name> <seconds>`; the log goes to `out/pc_runs/<name>/`.
5. **The Switch shaders:** `tools/linux/switch_shaders.sh` (needs the deko3d host tools in `out/deko3d_tools`:
   SPIRV-Cross and uam, from `tools/deko3d_build_tools.sh`).
6. **The Switch build:** `tools/linux/build_switch.sh`. The NRO is `app/out/switch/renut.nro`; copy it to
   `switch/naughty-bear/naughty-bear.nro` on the SD card, with the game's files in `game/` next to it.

### Optional

- **The shader cache** (fewer compiles on the first start): `python3 tools/deko3d_variant_cache.py --list
  app/out/pc/pipeline_list.bin`, then with `--generic --merge`. Its file goes next to the NRO as
  `deko3d_shaders.bin`. It is made from the game's shaders, so it is never committed.
- **PGO** (a faster NRO from a recording of real play):
  `BUILD_DIR=$PWD/app/out/switch-pgo-gen CMAKE_EXTRA="-DBANJO_PGO=generate -DBANJO_SWITCH_LTO=ON" tools/linux/build_switch.sh`
  makes the recording build ("Naughty Bear (PGO recording)"). Play it for 20 to 30 minutes, close it from HOME, merge
  the recording with `python3 tools/pgo_merge.py`, and build again with `-DBANJO_PGO=use`.

## The installer

`site/` (the web installer, for the repo's GitHub page), `tools/builder/` (the same builder as scripts) and
`tools/web/` (Clang, lld and the recompiler for the browser) make the NRO from a player's own copy of the game. They
come from the port's first base and are not yet updated for this one. Before the first release they get updated, and
their NRO must be byte-identical to `tools/linux/build_switch.sh`'s.

## Relinking FFmpeg or libmspack

Both are LGPL. To use a changed version, build it for devkitA64, put it where devkitPro's portlibs are, and run the
Switch build again: the NRO links them from there.

What is special to this game is in [naughtybear-notes.md](naughtybear-notes.md).
