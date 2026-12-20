# Naughty Bear NX

Naughty Bear: Gold Edition (Xbox 360) running natively on the Nintendo Switch, as homebrew. The game's own code is
recompiled ahead of time into ARM64 code for the Switch, and its graphics are drawn with **deko3d**, the Switch's
homebrew graphics API. It is not an emulator.

The port is built on [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base): the Renut
renderer for Switch ports of Xbox 360 games, with the fixes and optimisations of the other ports in one place. Its own
README is kept in [docs/ultimate-base-readme.md](docs/ultimate-base-readme.md).

> **Work in progress.** There is nothing to install yet. This page will change as the port does.

**No game content is included.** You need your own copy of the Xbox 360 game.

## State

| | |
|---|---|
| Game code | Runs on the Switch |
| Sound, controller, saves | Work |
| Graphics | Work in the menus and the first episode. Known glitch: while the small TV in the corner shows the other bears, the rest of the screen goes black |
| Speed | 30 fps, the game's own rate, in the parts tested, at stock clocks. Frame generation can show 60 |
| Other episodes | Not tested yet |
| Online | Not supported. The port hides the Xbox LIVE messages and prompts |

## What you need

- A Switch with Atmosphère.
- Your own copy of **Naughty Bear: Gold Edition** for the Xbox 360, the Games on Demand version (see below).
- Full memory: start it from a forwarder (Sphaira's works), or from the homebrew menu opened by holding **R** while
  starting a game. The album doesn't give the game enough memory.

### Supported copy

The port changes the game in places that belong to one exact version of its program (`default.xex`), so it only works
with that version.

| Copy | Title ID | `default.xex` sha256 |
|---|---|---|
| Naughty Bear: Gold Edition, Games on Demand | 464F07D8 | `3ad6b6af31488336e70a7b2846185c5f49b0ff9e22196363a2bdf3049cdb73a9` |

Other copies (the disc, other regions) are not tested. If yours has the same `default.xex`, it works.

### On the SD card

```
switch/naughty-bear/
  naughty-bear.nro
  game/                  the game's files (Default.xex, lu/, streams/, ...)
  naughtybear.toml       the settings, written by the port menu
  lsfg/                  only for frame generation (see below)
```

The log goes to `logs/` in the same folder.

**Four cores.** Started from a forwarder, the game sets the forwarder up to get the Switch's fourth CPU core: start it
once, close it, and start it again. If you make a new forwarder, delete the old one's `atmosphere/contents/<its id>/`
folder first, or the Switch says the game can't start.

**The first start** prepares the shaders once ("Stitching things up"). Later starts skip that.

**Clocks.** The port never changes the console's clocks or performance mode, and leaves nothing changed when it closes.

## Controls

| Switch | Xbox 360 |
|---|---|
| B / A / Y / X | A / B / X / Y (by place; by letter in the menu) |
| L / R | LB / RB |
| ZL / ZR | LT / RT |
| + | Start |
| − (tap) | Back |
| − (hold) | The port's menu |
| Sticks, D-pad | The same |

The game still shows the Xbox buttons on screen.

## The port's menu

Hold **−** to open it. The settings are saved in `naughtybear.toml`.

- **Game:** language, frame rate (30 as on the 360, or up to 60), FPS counter (style and corner), rumble, button
  layout, the menu's buttons, four cores.
- **Graphics:** resolution for handheld and for docked (full 1280x720 and 1920x1080 by default), dynamic resolution,
  anti-aliasing (SMAA), upscaling, MSAA and frame generation.
- **Controls:** the button mapping.
- **Achievements.**

**Frame generation** (off by default) doubles the frames shown, from 30 to 60, with LSFG. The FPS counter and Status
Monitor count the generated frames too. It needs your own copy of Lossless Scaling's `Lossless.dll` from version
**3.2.2**: later versions don't carry the shaders the Switch needs. Its shader cache goes in `lsfg/`. Nothing from
Lossless Scaling is part of this port.

## Building

Only for developers so far, on 64-bit Linux. Everything made from the game stays out of git (`app/assets`,
`app/generated`, `out/`, `app/out/`, `work/`).

1. Point `app/assets` at the folder with your copy's `Default.xex`.
2. Build the SDK and its code generator (the linux-amd64 preset, clang 21), then generate the game's code:
   `tools/linux/codegen.sh`.
3. The PC build, which also translates the shaders: `tools/linux/build_pc.sh`. Run it with `tools/linux/run_pc.sh`.
4. The Switch shaders: `tools/linux/switch_shaders.sh`.
5. The Switch build: `tools/linux/build_switch.sh`, with devkitA64, libnx and deko3d from devkitPro. The NRO is
   `app/out/switch/renut.nro`.

[docs/building.md](docs/building.md) has the base's full steps. [docs/naughtybear-notes.md](docs/naughtybear-notes.md)
has what is special to this game.

## Credits

- **Artificial Mind & Movement** (now Behaviour Interactive) and **505 Games**: the game, Naughty Bear.
- **[renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base)** and the ports it gathers,
  by ChanseyIsTheBest and many others; **[reNut](https://github.com/masterspike52/reNut)** (masterspike52), the
  Direct3D-level renderer.
- **[ReXGlue SDK](https://github.com/rexglue/rexglue-sdk)** and **[Xenia](https://xenia.jp)**: the recompiler and the
  Xbox 360 runtime. **[XenosRecomp](https://github.com/hedge-dev/XenosRecomp)**: the shader translator.
- **[nfsmw-nx](https://github.com/StevensND/nfsmw-nx)** (StevensND): the Switch layer of the SDK.
- **lsfg-deko3d** (PalindromicBreadLoaf): frame generation on the Switch.
- **[devkitPro / libnx](https://github.com/switchbrew/libnx)**, **[deko3d](https://github.com/devkitPro/deko3d)** and
  **uam** (fincs), **plume**.

[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) lists every project this builds on and its license.

License: [GPL-3.0](LICENSE). The SDK's Switch layer is BSD-3-Clause and the shader translator's changes MIT, as in
their own projects. The game is not covered by any of it.
