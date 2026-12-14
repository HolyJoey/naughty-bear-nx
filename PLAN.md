# Naughty Bear NX: plan

Naughty Bear (Xbox 360, 2010) running natively on the Nintendo Switch (homebrew, Atmosphère): the game's PowerPC code
recompiled ahead of time into native ARM64 code, its graphics drawn with deko3d. Later, from the same work:
Naughty Bear: Panic in Paradise.

Players build it from their own copy of the game (an Xbox 360 disc image). No game files are ever shipped.

## Repo

- GitHub: `HolyJoey/naughty-bear-nx` (private for now), local copy `~/naughty-bear-nx`, branch `main`.
- Game: **Naughty Bear Gold Edition** (Xbox 360). The user provides the disc image later.

## Rules

Same as the Buckshot and Fused 240 ports:
- Never commit or ship game content (code, art, sound, icon). The NRO ships without the game's icon.
- Port code: MIT. Commits as `HolyJoey <74293660+HolyJoey@users.noreply.github.com>`, nothing else in commit messages.
- Work files (game files, extracted data, generated code, test runs) go in `work/` (git-ignored, never committed).
- Test the real path on PC first (real game files, real recompiled code) before every Switch install.
- Tested at stock handheld clocks (CPU ~1 GHz, GPU 307 MHz). The port never changes clocks.
- Ask before starting each phase.

## Own work, and what we only look at

- **Ours:** everything in this repo. The deko3d parts start from our own Buckshot Roulette NX renderer (dkgl:
  device, queue, command and scratch memory, swapchain, shader compiling with uam and its cache, logging, frame
  stats, capture tools).
- **Looked at for ideas only, nothing copied, not credited:** the existing Naughty Bear recompilations (ReStuff,
  its Android port, NaughtyBearRecomp) and the Watch Dogs Switch port. From the Watch Dogs install, what we learned:
  the game files sit as plain folders next to the NRO (`game/` with `default.xex` and the data, `Update/` with the
  title update, `dlc/`), settings in a `.toml` beside it, and the shaders are compiled for deko3d ahead of time
  into a cache file.
- **Decision needed, the toolkit:** all of these projects are built on **rexglue-SDK**, an open Xbox 360
  recompiler plus runtime (the 360's kernel and system calls, GPU command processor, XMA audio). Its license is
  BSD-3 (parts come from Xenia, also BSD). Two ways:
  1. **Use rexglue-SDK as a tool and library (recommended).** BSD-3 only asks that its copyright and license text
     come along with the code and the NRO: a file in `LICENSES/`, like Godot's in the other ports. That's a license
     requirement, not a credit line, and the README doesn't have to name it. Everything Switch-specific is ours.
  2. **Write our own recompiler and runtime.** Fully ours, but that means re-doing a PowerPC-to-C++ recompiler, the
     360 kernel and XAM calls, the Xenos GPU and XMA audio: many months before the game even boots.

## Phases

### Phase 0: game files and first look (PC)
- The user provides the Gold Edition disc image. Extract it into `work/game/` (`default.xex` plus data). Note its
  title ID and version, and whether a title update exists.
- Unpack the xex (decrypt, decompress), list its functions, imports (kernel and XAM calls) and threads.
- Check what the game uses: render targets and resolves, texture formats, XMA audio, saves, video files.
- Result: a short report on size and special features in `PLAN.md`.

### Phase 1: running on PC (Linux, x86-64)
- Recompile with rexglue-SDK into C++ (`work/generated/`), build for Linux with its stock Vulkan renderer.
- Fix what the game needs: function boundaries, jump tables, game-specific calls.
- Reach the menu, then a full level. Same logging as Buckshot: slow frames, shader compiles, script and frame
  timings.
- This PC build stays the reference: every Switch change is tested here first where possible.

### Phase 2: Switch platform layer
- Build the recompiled code and runtime for ARM64 with devkitA64 and libnx (in the devkitPro podman image, like
  the other ports).
- Memory: the 360's 512 MB guest address space at a fixed address, plus the extra views the runtime uses of the
  same physical memory (the riskiest Switch part: mapping one memory block at several addresses).
- Threads (the 360's 6 hardware threads onto the Switch's 3 cores for the game), files from
  `sdmc:/switch/naughty-bear-nx/`, timers, input (Joy-Con and Pro Controller to XInput, rumble), audio (XMA
  decoding to the Switch's audio output), saves on the SD card, crash logs.
- First goal: boot with the null renderer (no picture) and reach the menu by sound and log.

### Phase 3: deko3d GPU backend
- A new backend for rexglue's Xenos command processor, next to its Vulkan one, on deko3d. The base (device,
  memory, command buffers, swapchain, present, uam compile and cache, stats, capture) comes from our Buckshot dkgl.
- Shaders: Xenos microcode to SPIR-V with the runtime's translator, then SPIR-V to GLSL, then uam to deko3d
  binaries. Cache them on the SD card, and add a "Preparing shaders" warm-up like Buckshot and Fused 240.
- The hard parts: EDRAM (the 360's render target memory, and resolves from it into textures), tiled big-endian
  textures and vertices, and the 360's special formats.
- Test with captures: the same frame drawn on PC (Vulkan) and on the Switch, compared side by side.

### Phase 4: performance at stock clocks
- Target a steady 30 fps in handheld mode.
- Lower render resolution with the UI kept sharp, thread placement on the three cores, shader cache and warm-up,
  fewer GPU waits.
- fps and slow-frame log per level, SaltyNX/Status Monitor FPS as in the other ports.

### Phase 5: port features
- Settings file (`naughty-bear-nx.toml`), button layout, a small menu (fps lock, resolution, debug overlay).
- Pause on HOME and sleep.

### Phase 6: release
- A tool that builds the SD files from the player's own disc image (checks the hash, extracts, recompiles or
  patches as needed), like the Buckshot pack builder.
- NRO without the game's icon, README, MIT license, `LICENSES/` (deko3d, libnx, uam and, with option 1,
  rexglue-SDK and Xenia).

### Phase 7: Panic in Paradise
- The same steps for the sequel, reusing the runtime and backend.

## Open questions for the user
1. Toolkit: rexglue-SDK (with its license file in `LICENSES/`) or fully our own recompiler and runtime?
