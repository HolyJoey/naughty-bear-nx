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
- **PGO** (faster game code from recordings of real play): the installer's kit has it in `tools/builder/game_code.profdata`, how
  often each function ran (names and counts, none of the game's code). To make a new one, with the kit in `work/kit` and
  a build folder of `build_pack.py --keep`:
  1. `python3 tools/pgo/build.py generate <build folder> out/pgo-gen` makes a recording NRO. Clang's counters, not GCC's:
     the installer compiles with Clang.
  2. Play it, on the Switch or in an emulator (only what runs counts, not how fast). It writes
     `sdmc:/naughty-bear-pgo/<N>.profraw` every minute.
  3. `python3 tools/pgo/build.py merge tools/builder/game_code.profdata <the recordings>`, then a new kit.

  The present one is six emulator sessions, in episodes 1, 2, 4, 5, 7 and 10 (2026-12-29). The one before it, on the Switch at
  stock clocks and with the kernel waits and thread priorities of its day: 45 ms a frame against 54 in scenes of 1,500 draws.
- **Measuring on the console:** `prototype_report_seconds` is 0 for play. The full report every 10 s stops the game for 60 to
  100 ms, so frame times are measured with `log_level = "warn"`, `renut_report_pacing_only = true` and 10 there.

## The installer

`site/` (the web installer, for the repo's GitHub page), `tools/builder/` (the same builder as scripts) and
`tools/web/` (Clang, lld and the recompiler for the browser) make the NRO from a player's own copy of the game. The
scripts and the website must make byte-identical files.

How it works:
- **What the player's computer builds:** only what is made from the game: the recompiled code (the base's own
  recompiler from `sdk/`, then `tools/post_codegen.py`) and the translated shaders. Everything else (the runtime, the
  port, libnx, deko3d, FFmpeg, ...) comes compiled in the kit.
- **Compiler:** the game's parts are compiled with Clang 21.1.8 and the NRO is linked with its lld: that exact version
  everywhere, LLVM's own release in the scripts (not a system's Clang) and the same source built for the browser (a browser can't run devkitA64's GCC). The release NRO is made by the builder itself,
  so it is the same file by construction.
- **Shaders:** outside the NRO, in `deko3d_glsl.bin` next to it (`-DBANJO_RENUT_RELEASE_SHADERS=ON`), made from the
  player's files by the base's own web installer, https://github.com/ChanseyIsTheBest/renut_nx_ultimate_installer
  (GPL-3.0: XenosRecomp, DXC, SPIRV-Cross and uam in WebAssembly). A scan of the executable and the unpacked `.lu`
  packages finds 508 shaders. 31 more are menu shaders the game compiles while it runs: the port needs its own
  versions of those.
- **The shader cache:** the builders also compile the shaders for the Switch's GPU (`site/lib/shader_cache.js`, uam in
  WebAssembly) into `deko3d_shaders.bin`, next to the NRO. Without it the console compiles each shader when it is first
  drawn, and the largest one takes it over four minutes: a new install looks frozen (2026-12-23).
  `tools/builder/shader_variants.txt` lists the forms to compile, by hashes and numbers. To add what a new run asked for,
  give its `pipeline_list.bin` (next to the NRO after a run) with all the earlier ones, each one twice:
  `python3 tools/deko3d_variant_cache.py --list A --raw-inputs A --list B --raw-inputs B --generic --glsl <the GLSL>
  --export-variants tools/builder/shader_variants.txt`. Without `--raw-inputs` the forms that depend on the vertex layout
  are missing, that largest shader's too. uam has to be built from `app/thirdparty/uam` (`tools/web/shader-tools.sh`):
  the base installer's own build lacks patches 16 to 19 and makes other code.
  Then `python3 tools/builder/fill_variants.py <the GLSL>`: it adds the other light settings and the other screen mode of
  each form (handheld and docked ask for different ones, and an emulator run is usually docked).
- **`.lu` packages:** the header is at 0x20. The word at +0x14 gives a table's place (kind 0 stored or 2 LZX, unpacked
  size, chunk size, chunk count, place of the packed sizes); the word at +0x20 gives the data's. LZX has a 1 MB window
  and no padding byte after an odd stored block (libmspack expects one).
- **Clang:** the game's files need `-ffixed-x27` (`rex/ppc/fixed_ctx.h`), but take the guest registers from their argument
  (`fixed_ctx_on.h`): Clang reads x27 anew at every use, which made the code 12 % bigger and turned small whole numbers
  copied as floats into 0 (a black screen, 2026-12-22: the game's own shader compiler made other shaders). `renut_register.cpp` becomes a loop over
  `PPCFuncMappings`: its 71,038 calls take Clang over ten minutes. lld needs a PT_TLS segment, `.tdata` at 64 bytes
  and `.main.tls` as NOLOAD in the linker script.
- **The recompiler** runs without the runtime, as WebAssembly (`tools/web/recompiler`, `tools/web/build-recompiler.sh`):
  the same output as `sdk/`'s, in Node on every system and in the browser.
- **Before a release, run the made NRO in an emulator too**, into episode 1: identical files only prove that the builders
  agree. Ryujinx needs the fixes of ChanseyIsTheBest/ryujinx, a newer system version than its 3.0.0 (16.1.0 works), and in the toml
  `renut_prefetch_selftest = false` and, without firmware, `menu_shared_fonts = false`; the NRO goes in
  `sdmc:/switch/katamari-nx/katamari-nx.nro`. The speed only shows on a console.
- **The optimising step** (`tools/post_codegen.py`, half an hour and more) is not run by the website: it applies a patch
  to the player's own recompiled code instead (`tools/builder/patch_make.cpp` makes it, `site/lib/patch.js` applies it,
  about a second). The patch holds words of the port's own source code (`tools/builder/patch_words.py`) and places in the
  player's files, nothing of the game: the maker refuses to write any other word or number.
- **The kit needs what the tools read,** `sdk/src` too: without it some optimising steps do nothing, silently. After a change
  compare the `app/generated` of a `build_pack.py --keep` folder with your own.
- **Try a new install too:** only what the website saves, with no `naughtybear.toml` and no save from before. 1.0.0 didn't start
  that way, because every test folder had an older settings file (2027-01-01).
- **Publishing the website:** `work/site-dist` (`tools/web/make_site.py`) as the only commit of the branch `gh-pages`.

## Relinking FFmpeg or libmspack

Both are LGPL. To use a changed version, build it for devkitA64, put it where devkitPro's portlibs are, and run the
Switch build again: the NRO links them from there.

What is special to this game is in [naughtybear-notes.md](naughtybear-notes.md).
