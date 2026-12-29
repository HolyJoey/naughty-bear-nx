# Naughty Bear NX

Naughty Bear: Gold Edition (Xbox 360) running natively on the Nintendo Switch. The game's own code is recompiled
ahead of time for the Switch's ARM CPU, and its graphics are drawn straight through the Switch's own GPU API,
**deko3d**, by the Renut renderer. It is not an emulator. It aims for the game's own **30 fps** at full 3D resolution
(1280x720 handheld, 1920x1080 docked), and **frame generation** can double the frames shown. See
[Speed](#speed) for what to expect.

**Single player only.** The game's multiplayer was online, over Xbox LIVE, and isn't available in this port.

**No game content is included.** You need your own copy of the game: **Naughty Bear: Gold Edition** for the Xbox 360,
the Games on Demand version.

## Install

You build the game yourself from your own copy, in your browser. Nothing is uploaded.

1. Open **[the installer](https://holyjoey.github.io/naughty-bear-nx/)** on a computer and pick your copy: the Games on
   Demand folder (`464F07D8`), or a folder with the game's files or its disc image (`.iso`) in it. The page checks that it
   is the right version.
2. Press **Start building** and keep the tab open. It takes about 15 to 45 minutes, once.
3. Save it to your SD card. Everything ends up in `sdmc:/switch/naughty-bear/`.
4. **Recommended: a 39-bit, 4-core forwarder.** Make a forwarder of `naughty-bear.nro` with a 39-bit address space (in
   Sphaira, say), start the game from it once and close it: the game sets the forwarder to 4 cores by itself. Start it
   again, and from then on it runs on all 4 cores.
5. Without a forwarder, start it from the homebrew menu opened through a game (hold **R** while starting any game): that
   works, with three cores. The album doesn't give the game enough memory.

**A new version of the port:** build it again and pick **Update only** at the end, a small zip without the game's files.
Your save and your settings stay.

**Rather not in the browser?** The [release](https://github.com/HolyJoey/naughty-bear-nx/releases) has the same builder
as a script for Windows, Linux, Steam Deck and Apple Silicon Macs. It makes exactly the same file. Its `README.txt` says how.

The first start shows "Stitching things up" while it prepares the shaders; later starts skip it.

Made a new forwarder and the Switch says the game can't start? Delete the old forwarder's
`atmosphere/contents/<its id>/` folder and start it again.

### Supported copy

The port only works with one exact version of the game's program. Other copies (the disc, other regions) aren't
tested: if your `Default.xex` has the same sha256, it works.

| Copy | Title ID | `Default.xex` sha256 |
|---|---|---|
| Naughty Bear: Gold Edition, Games on Demand | 464F07D8 | `3ad6b6af31488336e70a7b2846185c5f49b0ff9e22196363a2bdf3049cdb73a9` |

## Speed

At the console's standard clocks it mostly runs at **25 to 30 fps**, with some dips in busy places (first episode). The later
episodes are heavier. The processor is what limits it most.

To make it smoother:
- **Dynamic resolution** (Port options, Graphics; off by default): lowers the 3D resolution for a moment when the graphics chip
  is busy. Worth turning on.
- **A small to medium overclock**, if you already use a tool for that (sys-clk, say). The processor's clock helps most. The port
  never changes the clocks itself.
- **Frame generation** (Port options, Graphics; off by default): shows up to twice as many frames. It needs a file of your own,
  see [Port menu](#port-menu).

## Controls

Buttons work by their place on the controller, as on an Xbox pad: the Switch's **B** is the Xbox's **A**. The game
still shows the Xbox buttons.
- **A / B / X / Y, L / R, ZL / ZR, sticks, D-pad**: the Xbox pad's.
- **+**: Start.
- **−** tapped: Back. **−** held: the port menu.

## Port menu

Hold **−** to open it, or pick **Port options** on the game's main menu. Settings save to `naughtybear.toml` next to
the NRO.
- **Game**: the 30 fps cap (on, or off for no cap), the FPS counter (its style and corner), camera speed (how fast the right
  stick turns the camera).
- **Graphics**: 3D resolution for handheld and docked, dynamic resolution, upscaling, anti-aliasing, MSAA, frame generation.
- **Controls**: the button mapping, the sticks, rumble.
- **System**: language, 4-core mode, the render thread (on is usually a little faster), the buttons that open this menu.
- **Achievements**: the game's.

Defaults: 30 fps cap on, camera speed 100 %, full resolution, SMAA on, dynamic resolution off, frame generation off,
render thread on, FPS counter off.

**Frame generation** doubles the frames shown, 30 to 60, with LSFG (Quality mode by default). The FPS counter and
Status Monitor count the generated frames too. It needs your own `Lossless.dll` from **Lossless Scaling 3.2.2**;
newer versions don't carry the shaders the Switch needs. Nothing from Lossless Scaling is included.

The port never changes the console's clocks or performance mode. There's no Xbox LIVE: the port hides its messages
and prompts, and choosing Multiplayer says that it isn't available.

## Known problems

- Below 30 fps in busy places at the standard clocks (see [Speed](#speed)).
- A short stop where the game loads the next area, such as at a gate.
- Only the first episode has been played on the Switch so far. All ten start and play in an emulator, but nobody has
  finished the game yet.

## Problems?

Open an issue under [Issues](https://github.com/HolyJoey/naughty-bear-nx/issues), or message me on Discord:
`holyjoey.` (the dot at the end is part of the username). Say what happened right before.

A log helps. Logging is off by default: add the line `log_level = "info"` to `naughtybear.toml`, play until the
problem happens, and send `sd:/switch/naughty-bear/logs/` and `deko3d.log` next to the NRO.

## Building

See [docs/building.md](docs/building.md). What's special to this game is in
[docs/naughtybear-notes.md](docs/naughtybear-notes.md). The levels checked so far: [docs/tested-levels.md](docs/tested-levels.md).

## Credits

- **Artificial Mind & Movement** (now Behaviour Interactive) and **505 Games**: the game, Naughty Bear.
- **[ChanseyIsTheBest](https://github.com/ChanseyIsTheBest)**: this port is built on
  [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base), the Renut renderer with the
  fixes of many Xbox 360 Switch ports in one place.
- **[reNut](https://github.com/masterspike52/reNut)** (masterspike52): the Direct3D-level renderer.
- **[ReXGlue SDK](https://github.com/rexglue/rexglue-sdk)**, **[Xenia](https://xenia.jp)** and
  **[XenosRecomp](https://github.com/hedge-dev/XenosRecomp)**: the recompiler, the Xbox 360 runtime and the shader
  translator.
- **[StevensND](https://github.com/StevensND)** ([nfsmw-nx](https://github.com/StevensND/nfsmw-nx)): the Switch layer of
  the SDK. **PalindromicBreadLoaf**: lsfg-deko3d, frame generation on the Switch.
- **[devkitPro / libnx](https://github.com/switchbrew/libnx)**, **[deko3d](https://github.com/devkitPro/deko3d)** and
  **[uam](https://github.com/devkitPro/uam)** (fincs).

Copyright (c) 2026 HolyJoey (the Naughty Bear port) and ChanseyIsTheBest (the base).

Licenses: [GPL-3.0](LICENSE); every project this builds on and its license is in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
