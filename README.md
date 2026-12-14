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
| Graphics | Work on the PC, in the menus and the first level. Not seen on a Switch yet |
| Speed on the Switch | Not measured yet. The goal is a steady 30 fps in handheld mode at stock clocks |
| Other episodes | Not tested yet |
| Online | Not supported. The game runs as if there is no connection |

[PLAN.md](PLAN.md) has the details and what comes next.

## What you will need

- A Switch with Atmosphère.
- Your own copy of **Naughty Bear: Gold Edition** for the Xbox 360.
- The homebrew menu with full memory: hold **R** while starting a normal (39-bit) game. Opening it through the album
  doesn't work, the game needs more memory than that gives. A forwarder is planned for the release.

The plan for the release is a tool that makes the files for the SD card from your own copy.

## Controls

Buttons work by their place on the controller, so the Switch's **B** is the Xbox's **A**.

| Switch | Xbox 360 |
|---|---|
| B / A / Y / X | A / B / X / Y |
| L / R | LB / RB |
| ZL / ZR | LT / RT |
| + / - | Start / Back |
| Sticks, D-pad | The same |

The game still shows the Xbox buttons on screen.

## Building

Only for developers for now, on 64-bit Linux. You need git, CMake 3.25 or newer, Ninja, Clang and lld 21, Podman, Meson,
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
| `tools/` | Setup scripts |

## Credits

**The game:** *Naughty Bear* (2010) and its *Gold Edition* were made by **Artificial Mind & Movement** (A2M, later
Behaviour Interactive) and published by **505 Games**. The game, its characters, art and sound are theirs. This port
only makes it run on the Switch.

**Tools the port is built with:**
- **[rexglue-SDK](https://github.com/rexglue/rexglue-sdk)**: the recompiler and runtime, with parts from
  **[Xenia](https://github.com/xenia-project/xenia)**
- **[devkitPro / libnx](https://github.com/switchbrew/libnx)**, **[deko3d](https://github.com/devkitPro/deko3d)** and
  **[uam](https://github.com/devkitPro/uam)**
- **[SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross)**

## License

The port's own code is under the [MIT license](LICENSE). That doesn't cover the game, or the tools above and the patches
to them in `nx/patches/`, which keep their own licenses.

A fan project, not connected to the makers of the game.
