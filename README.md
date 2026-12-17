# Naughty Bear NX

Naughty Bear: Gold Edition (Xbox 360) running natively on the Nintendo Switch, as homebrew. The game's own code is
recompiled ahead of time into ARM64 code for the Switch, and its graphics are drawn with **deko3d**, the Switch's
homebrew graphics API. It is not an emulator.

> **Work in progress.** There is nothing to install yet. This page will change as the port does.

**No game content is included.** You will need your own copy of the Xbox 360 game.

## State

| | |
|---|---|
| Game code | Runs on the Switch |
| Sound, controller, saves | Work on the Switch |
| Graphics | Work on the PC and the Switch, in the menus and the first level. Some glitches left on the Switch |
| Speed on the Switch | Menus 30 fps, the first level about 7 fps so far. The goal is a steady 30 fps in handheld mode at stock clocks |
| Other episodes | Not tested yet |
| Online | Not supported. The game runs as if there is no connection |

[PLAN.md](PLAN.md) has the details and what comes next.

## What you will need

- A Switch with Atmosphère.
- Your own copy of **Naughty Bear: Gold Edition** for the Xbox 360, the Games on Demand version (see below).
- The homebrew menu with full memory: hold **R** while starting a normal (39-bit) game. Opening it through the album
  doesn't work, the game needs more memory than that gives. A forwarder with a 39-bit address space should work too,
  straight away, with no normal start first (not tested yet).

### Supported copies

The port changes the game in places that belong to one exact version of its program (`default.xex`), so it only works
with that version. The build scripts check this themselves and stop for any other copy.

| Copy | Title ID | How to recognise it | `default.xex` sha256 |
|---|---|---|---|
| Naughty Bear: Gold Edition, Games on Demand | 464F07D8 | the package `464F07D8/00007000/DDF343D209AAD6A16F93` | `3ad6b6af31488336e70a7b2846185c5f49b0ff9e22196363a2bdf3049cdb73a9` |

Other copies (the disc, the first release without Gold Edition, other regions) are not tested. If yours has the same
`default.xex`, it works.

The release will have build scripts for Windows, macOS, Linux and Steam Deck, and later a website, that make the files
for the SD card from your own copy. The scripts are being written (`tools/builder/`).

## Controls

Buttons work by their place on the controller, so the Switch's **B** is the Xbox's **A**.

| Switch | Xbox 360 |
|---|---|
| B / A / Y / X | A / B / X / Y |
| L / R | LB / RB |
| ZL / ZR | LT / RT |
| + | Start |
| − | The port's menu |
| Sticks, D-pad | The same |

The game still shows the Xbox buttons on screen.

Press **−** to open the port's menu: a frame rate counter, the frame rate (30 as on the 360 at first, or up to 60),
the 3D resolution, set apart for handheld and docked (full 1280x720, or half size scaled up with AMD FSR 1, which is
the default and much faster; the HUD stays sharp), FSR's sharpness, fast resolves, rumble on or off, buttons by letter (A is A)
instead of by place, and the Xbox LIVE messages. These are hidden at first: the port has no Xbox LIVE, so "Not connected
to Xbox LIVE" and the prompt to sign in before each episode are left out. The settings are saved in `naughtybear.toml`
next to the game.

## Building

### For players

The release zip has `build_pack.bat` (Windows) and `build_pack.sh` (Linux, macOS on Apple Silicon, Steam Deck). Give it
your copy of the game; it checks that it is the supported one, recompiles it, compiles it for the Switch and puts the
`switch` folder for the SD card next to the script. It needs Python 3. The first time it downloads Clang 21.1.8 from
the LLVM project (about 2 GB) and the recompiler from rexglue's releases (about 120 MB). At the end it prints the NRO's
sha256, to compare in bug reports. The code is in `tools/builder/`; `make_kit.py` and `make_release.py` make the
release from a developer build.

A website that does the same in the browser, with nothing to install, is ready in `site/` and goes online with the
first release. Pick the game's folder, press build (about 50 MB of tools are downloaded, then 10 to 40 minutes), and
save the files straight to the SD card (Chrome, Edge) or as a zip. It makes the very same NRO as the scripts.
`tools/web/` builds its parts: Clang and lld and the recompiler in WebAssembly.

### For developers

Only on 64-bit Linux for now. You need git, CMake 3.25 or newer, Ninja, Clang and lld 21, Podman, Meson,
bison, flex and Python's Mako. Everything that is downloaded or made goes into `work/`, which git ignores.

1. `tools/setup_sdk.sh` gets the recompiler and builds it.
2. Put the files of your copy into `work/game/`, so that `work/game/Default.xex` exists.
3. Recompile the game and build it for the PC:
   ```sh
   cd pc
   ../work/rexglue-sdk/out/install/linux-amd64/bin/rexglue codegen naughtybear_manifest.toml
   cmake --preset linux-amd64
   cmake --build --preset release
   cd ..
   ```
4. `tools/setup_nx.sh` gets the Switch toolchain and builds `work/build-nx/naughty-bear.nro`.

The files go to `/switch/naughty-bear/` on the SD card, with the game's files in `game/` next to the NRO. The log is in
`logs/` there.

These steps haven't been run from start to finish on a clean computer yet.

| Folder | What is in it |
|---|---|
| `nx/` | The Switch port: memory, threads, files, sound, controllers, loading screen |
| `nx/dkvk/` | The graphics: the part of Vulkan the game's renderer uses, on top of deko3d |
| `nx/tests/` | Tests that run the Switch code on a PC |
| `pc/` | The PC build, to compare with |
| `tools/` | Setup scripts; `tools/builder/` makes the Switch files from a player's copy |

## Credits

- **Artificial Mind & Movement** (now Behaviour Interactive) and **505 Games**: the game, Naughty Bear
- **[rexglue-SDK](https://github.com/rexglue/rexglue-sdk)** and **[Xenia](https://github.com/xenia-project/xenia)**:
  the recompiler and the Xbox 360 runtime. The Switch port and the deko3d graphics layer are new.
- **[devkitPro / libnx](https://github.com/switchbrew/libnx)**, **[deko3d](https://github.com/devkitPro/deko3d)** and
  **[uam](https://github.com/devkitPro/uam)** (fincs), **[SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross)**

License: [MIT](LICENSE) for the port's own code. The game, the tools above and the patches to them (`nx/patches/`) keep
their own.
