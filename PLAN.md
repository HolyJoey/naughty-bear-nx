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
  `sdmc:/switch/naughty-bear/`, timers, input (Joy-Con and Pro Controller to XInput, rumble), audio (XMA
  decoding to the Switch's audio output), saves on the SD card, crash logs.
- First goal: boot with the null renderer (no picture) and reach the menu by sound and log.

### Phase 3: deko3d GPU backend
- Built as **dkvk** (`nx/dkvk`): the part of Vulkan that the runtime's own Vulkan backend uses, on top of deko3d, so
  that backend (EDRAM, resolves, textures) stays as it is. The PC build can present itself as the Switch's GPU
  (`nx/tests/gpu/play.sh`), and with `DKVK=1` it runs over dkvk and a stand-in for deko3d that checks every call.
- Shaders are compiled on a PC into one file (`nx/tests/gpu/shaders.sh`), which goes to `/switch/naughty-bear/shaders.bin`
  on the SD card. uam is in the program too, for shaders that aren't in the file. The file comes from the player's own
  copy, so it is never shipped: the Phase 6 tool makes it.
- The graphics code keeps copies of guest memory and has to notice writes to it. The physical memory therefore lies at
  its 0xA0000000 view, where the kernel can make pages read only. Without that, about 40 MB went to the GPU per frame;
  now about 1.5 MB. If the kernel refuses, watched pages are taken out of the view instead (slower).
- State: the PC build runs through menus and a level over dkvk without a wrong call. Not seen on a Switch yet.
- First start on a Switch with graphics (2026-12-15, normal build, 3 cores): the loading screen, the game's first frame
  2.2 s after it, then a GPU method error, `[b197:3ef] = 0xffffffff`: the multisample sample mask, which holds 16 bits,
  got dkvk's default of all 32. Both runs the same, at the first 4x MSAA target. The mask is 16 bits now, and the
  deko3d stand-in refuses more, so the PC check catches it; over the stand-in the PC run goes into Episode 1 clean.
- Then 30 fps steady but a black picture, only the FPS patch on it. dkvk saves the images of pictures 300, 900 and 1800
  when `/switch/naughty-bear/capture` exists (`nx/tests/gpu/captures.py` turns them into PNGs). They showed the game
  drawn right all the way to the swap texture, and the gamma step's output (an A2B10G10R10 image) all (0, 0, 0, 1).
  Cause: the gamma ramp is a texel buffer read with texelFetch and no sampler, which SPIRV-Cross lists among the
  separate images; the GLSL conversion only gave slots to textures and samplers, so the ramp kept binding 0, the swap
  texture's slot. Texel buffers have their own slots now (shader file version 2). The stand-in draws nothing, so it
  could not see this one.
- With that the title screen and the menus show on the Switch (2026-12-16). Starting Episode 1 then failed:
  `dkQueueFlush: gpu channel kickoff failed`, right as the level made its render targets. A flush there had about 800
  entries for the GPU's command FIFO (the ring holds 2048), mostly the two full barriers of each texture upload, and
  more on the Switch, where the load is one long frame. dkvk cuts a command buffer into lists of up to 256 entries now
  and flushes each; the stand-in counts the entries of each flush and complains past 1024.
- That did not fix it. The GPU service's own code for the refused flush (logged now): 0xd5c, Timeout. The GPU stops
  at something in the level's first frames and the FIFO fills up behind it. With a file `trail` next to the NRO,
  dkvk makes the GPU finish every draw, dispatch and texture copy before the next and write its number; on the
  timeout the log names the step it stopped at and its shaders (dkvk/trail.cpp).
- The trail (2026-12-16) ended in a texture load's compute dispatch, a shader without loops: the GPU was behind, not
  stuck. A level frame has about 2000 barriers and 660 texture uploads (37 MB); each full barrier was an entry of the
  FIFO, so a few frames filled its ring and the flush timed out while the GPU worked them off. Barriers that order
  copies now send only the host's wait for idle (SetReference, which DkBarrier_Full sends too) and keep the entry;
  full barriers stay before indirect draws. In the level a flush has at most 4 entries now (stand-in).
- The GPU profile (dkvk/profile.cpp, on with a `profile` file next to the game) showed a level frame at about 460 ms
  of GPU work, 300 ms of it copying the stencil when the EDRAM moved to a depth buffer: uam (Mesa's nvc0 back end)
  can't export stencil, so rexglue did it in eight draws per copy, one a bit, each per sample. The new setting
  gpu.xenos.transfer_stencil (off on the Switch) clears the stencil instead. On the PC with the Switch's features the
  level went from 12 to 28 fps with no visible change (2026-12-16).
- The host's wait for idle without the FIFO entry didn't wait for deko3d's copy engine. Now a full barrier comes
  only where a copy happened since the last one, or before a copy of drawn data (at most 257 entries a flush, stand-in).
- A skinned bear was sometimes drawn as long streaks: the GPU's L2 kept old copies of memory the host had written
  (constants, vertices). Every command buffer now starts by invalidating the GPU's caches, as Vulkan's submit implies.
- With the stencil copy gone a level frame is about 170 to 200 ms of GPU work (profile, 2026-12-16), spread over many
  draws: full-screen passes of about 5 ms each, about 60 resolve dispatches of 1 ms, 2400 draws.
- Tried (2026-12-16): drawing every multisampled target with one sample (RB_SURFACE_INFO's msaa_samples cleared
  as it's written). The menus looked the same, but the level broke (red blocks): its 4x targets are read back
  in ways that need the samples. Not kept.
- The bear burst into spikes now and then on the Switch (2026-12-16): the GPU had old data of memory the game wrote.
  With `check-copy` next to the game, every 150 pictures the GPU's copy of every page the CPU wrote and that counts
  as valid is compared with memory (dkvk's memory can be read; on the PC over dkvk and the deko3d stand-in, which now
  writes inline uploads too). In the level 6 pages differed each time: memory the game freed and used again. The
  runtime watched a page only in the views where the title had it committed, but a physical page stays writable in
  every view (released aliases stay accessible), and the game wrote it through its 0xC0000000 view. A page is now
  watched by the access its host page really has. The PC's stand-in for the kernel's svcMapProcessMemory copied the
  shown pages' permission (mremap does); the kernel maps them writable, and so does the stand-in now.
- The level draws its scene in two tiles (predicated tiling): the same 865 draws run twice a frame. Drawing it once
  is a candidate (prostreet-nx's `render_single_tile`), but the game shifts each tile its own way.
- Barriers in a level frame (stand-in): about 85% are around rexglue's uploads of game memory (about 650 a frame:
  shaders -> copy, copy -> shaders, copy -> copy). Uploads up to 64 KB from memory the CPU sees now go into the
  command list (dkCmdBufPushData, written by the 3D engine in order): no copy engine, no host wait for idle, and
  none between two of them. Larger copies (about 90 a frame, 31 MB) still use the copy engine.
- Texture samples with the coordinate's own gradients are plain biased samples now (2866 of them were explicit,
  384 are left): no change in the level's frame rate on the Switch.
- Episode Select runs at 16 to 21 fps on the Switch, the other menus at 30. dkvk logs every 10 s how long the runtime
  waited for the GPU per picture, to tell the GPU's share from the CPU's.
- The button icons in the menus' hints (A, B) lack their right half on the Switch; the rest of the picture is placed
  as on the PC (screenshot of the main menu, 2026-12-16). Not found yet.
- Objects near the camera turning see-through in the forest: the plain PC build does the same, so it is the game's own
  camera fade (checked 2026-12-15). The dark smudges on the house floor and the black patch on its wall: the plain
  build has them too, in the same places (`work/tmp/house.sh`: the same camera turns in both builds). Not ours.
- Sound on the PC (2026-12-15): the runtime's mixer gets the game's sound at normal levels (peaks about 0.13 to 0.15,
  gain 1, 5.1) from the title screen into the level, seen with gdb on `rex::apu::MixSurround`. The test runs start muted
  (`work/start.sh`, `GAME_MUTE=false` to unmute).
  - Recorded (2026-12-15): the earlier silence was the audio server putting the game's stream back on the speakers (it
    remembers each program's last device, so `PULSE_SINK` is ignored). Moving the stream to a null sink with
    `pactl move-sink-input` and recording its monitor works, with nothing to hear. 68 s from the title into Episode 1:
    the port's static build and the plain PC build give the same levels (peaks 0.3 to 0.45, RMS about 0.045 in the
    level), the same spectral flatness over time and as many sharp transients (67 and 70). No clipping. So the port's
    own code passes the sound on unchanged; what the Switch's audio output does with it is still to hear there.
- Later episodes on the PC: they unlock only after Episode 1 is won, and random play scores 100 to 200 points. The save's
  `SCORES.DAT` is a 12-byte header (version, CRC32 of the rest, length) and 111 big-endian numbers; the first is
  Episode 1's score. Writing high scores (or small values, like 5) there shows Episode 1's, ignores the rest and unlocks
  nothing: the unlocks are kept somewhere else, not found yet.
- Episode 1 played further on the PC (2026-12-15, the static build over the Switch's GPU profile, hidden): restart from
  the pause menu, points, the "Points to go: Completed!" objective and its bonus, the next one ("Cross the Gate to the
  Factory") with the green guide arrows, tips. About 25 minutes, no new warnings in the log. Not reached: the gate.
  - For tests: the game keeps named values as a 32-bit hash and a big-endian float. The score is hash 0x11A4D4B7, the
    level's points target the next one, 0xAD46F213 (2,500 in Episode 1; at physical 0x08CEBC34 both times). Writing a
    small target there, then smashing a window, completes it. The score itself is written back every frame.
  - Walking by pictures is slow: the camera turns as the bear walks. Next time: find the bear's position and the
    camera's angle in memory and steer by them (the camera's matrix was at physical 0x0779B220).

The plan this started from:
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
- PGO and LTO (2026-12-15), not measured on a Switch yet:
  - PGO: `NX_PROFILE=generate` makes a PC build (`work/build-pgo`) that counts where the game spends its time. The Switch
    build uses those counts (`NX_PROFILE=<file.profdata>`). Both compile the same sources, so the counts fit the Switch's
    code wherever the two compile alike; Clang ignores the rest.
  - LTO: `NX_LTO=ON` compiles to LLVM bitcode, lld optimizes across files and makes one object, which devkitA64's
    linker links as always.
  - First counts: 8 minutes of play in the first level on the PC (`work/pgo/naughty-bear.profdata`). They fit the
    Switch's code: in a sample file 299 of 300 functions matched.
  - `work/build-nx-fast` has both; its NRO says `0.1.0-fast` in the Homebrew Menu and goes on the card as
    `naughty-bear-fast.nro`, next to the normal one, to compare. The counts come from running the game, so they are
    made on our side; whether the release may ship them (counts per function, no code) is still to decide.

### Phase 4b: our own renderer at the level of the game's Direct3D calls (chosen 2026-12-16)
- Why: at stock handheld clocks a level frame is 175 ms of GPU work (target 33). The runtime imitates the 360's GPU
  (EDRAM, resolves, transfers, generic texture code in every shader), and the scene itself is 1700 draws at
  1280x720, drawn once (no tiling). Other Switch ports that reach 30 fps (MCLA with the renut renderer) take the
  game's Direct3D calls instead and draw the 3D at about half size with FSR. Making the game ask for a smaller
  device isn't enough: it has 1280x720 in its own render code (about 13 places for 1280, 25 for 720).
- Ours, written from the idea only (renut and MCLA are GPL-3.0; this port is MIT): hooks on the XDK Direct3D
  functions built into Default.xex (draws, clears, resolve, shaders and vertex declarations, command buffers),
  render targets and resolves as host images at any scale (half size, then FSR 1 to 720p, UI sharp), the runtime's
  Xenos shader translator and dkvk underneath, no PM4 command processor and no EDRAM for the game's draws.
- Steps: (1) find the XDK Direct3D functions in Default.xex and the device structure they keep their state in; (2)
  a draw path on the PC (real GPU) that matches the current renderer's picture; (3) render targets, resolves and
  textures without EDRAM; (4) half-size 3D and FSR; (5) the Switch.
- Status (2026-12-17): steps 1 and 3 done in the runtime rather than with a new draw path, which turned out to be
  enough for half size: resolves skip EDRAM (`gpu.xenos.host_resolve_copy`) and the scene draws at half size
  (`gpu.xenos.half_size_scene`), both on for the Switch and matching on the PC; see `nx/renderer/xdk-d3d.md`. Next:
  measure on the Switch. FSR 1 is in (2026-12-17), and the port menu switches all of it while playing. First Switch test: half size barely changes the fps, and FSR's sharpening looks worse.
- Step 1 so far: Direct3D_CreateDevice is sub_82F26FA0 (called by sub_82B91250 with 1280x720); the library is around
  0x82F20000-0x82F50000. Functions writing PM4 draw headers (DRAW_INDX_2): sub_82F22F78, sub_82F230D0, sub_82F2FD48,
  sub_82F398F0, sub_82F3CF28; indirect buffers: sub_82F2E9B0, sub_82F36830, sub_82F3B498.

### Phase 5: port features
- Settings file (`naughtybear.toml`), button layout, a small menu (fps lock, resolution, debug overlay).
- Pause on HOME and sleep.
- Done on the PC (2026-12-15), not tried on a Switch:
  - The port menu: − (the 360's Back, which the game doesn't use; both sticks until 2026-12-16). FPS counter, rumble on/off, buttons by place or by letter. Saved in
    `naughtybear.toml`. The game gets no input while it is open, but keeps running.
  - Its look (2026-12-15), picked from three mockups: a red felt patch with stitched edges and a yellow "Port options"
    tab, like the game's pause menu; the FPS counter is a small green patch in the top right corner. Drawn with ImGui's
    shapes and two fonts built into the program (Chewy and Nunito ExtraBold Italic, latin only, `nx/src/fonts/`).
  - "Xbox LIVE messages: Hidden / Shown" (2026-12-15), on (hidden) by default. The port has no Xbox LIVE, so these
    only told the player what they can't change. Done without faking a sign-in: tried, telling the scripts player 1
    is on Xbox LIVE made the game read Live friends and stats and crash.
    - The texts: the game's packages are unpacked by `sub_82B63988`; the port looks at each piece and turns "Not
      connected to Xbox LIVE" and the leaderboards prompt's text into spaces (UTF-16 big-endian, same length, so the
      string table stays as it was). Gone from the score in levels and from High Scores on Episode Select. Takes effect
      at the next start, since the packages are unpacked once.
    - The prompt "You must be signed in to Xbox LIVE if you want your score to be saved to the leaderboards." before
      each episode: its key `$$sharedmenu_trc_leaderboards_disclaimer` goes through the game's text lookup
      (`sub_829DF6C0`) when it comes up; the port then presses A for player 1 (a tenth of a second down, one up) until
      the scripts' `PopUserPrompt` (`sub_8259BD38`) runs, 3 seconds at most. Its only answer is OK. On the PC it is gone
      after about 0.15 s, and Episode Select stays where it was. Works at once when switched.
    - Checked on the PC both ways: on, no prompt and no texts, Episode 1 starts as before; off, both as in the game.
  - "30 fps lock" (2026-12-15), on by default: the runtime's `gpu.vsync`. With vblanks at the screen's pace the game
    shows a picture every other one, 30 a second, as on the 360; without them as many as it can (the Switch's
    swapchain still waits for the screen, so at most 60). Switches at once. The game keeps its speed unlocked: it times
    itself by the clock (`mftb`, the performance counter), and in the first cutscene, timed by its subtitles, the same
    lines came 7.4 to 7.7 s apart in a locked and an unlocked run over 45 s (the unlocked one loaded faster), with no
    drift. On the PC the title screen runs at 400 fps unlocked. Switch frame rates: not measured yet.
  - HOME and sleep: the system stops the whole process. The game's clock leaves that time out, so level timers don't
    run on meanwhile. The log says how much was left out.

### Phase 6: release
- Near the end, the same two ways to build as the Buckshot repo. Both make the SD card files from the player's own copy
  (check the hash, extract, add what is missing), and both must give the same result:
  - [ ] **Build scripts** for Windows (`.bat`), Linux, macOS and Steam Deck (`.sh`), in the release zip.
  - [ ] **A styled builder website** on GitHub Pages, in the look of the game but without its art: pick the game file, get
    one zip. Everything happens in the browser, nothing is uploaded.
  - The loading screen's picture (`nxeart`) and the shaders (`shaders.bin`) come from the player's copy too.
  - Unlike Buckshot's, our NRO has the game's recompiled code in it, so a finished NRO can't simply be put in the
    release. The player's side has to make that part from their own copy.
  - Looked into for the website (2026-12-14): looks possible, not proven. It would do four steps in the browser:
    recompile the xex to C++ (15 s on our PC), compile that with a Clang that runs as WebAssembly, link it with our own
    part (compiled beforehand), and zip it with the game's files. The game's code is 224 files. The three measured took
    2.4 to 4.1 s and up to 241 MB of memory each on the PC, and they can be compiled side by side.
  - Still to test: whether a WebAssembly Clang can make ARM64 code (the ready-made package may only make WebAssembly, then
    we build our own), and how much slower it is. The recompiler needs a WebAssembly build too, without its 4.5 GB mapping.
  - The website can leave out the shaders at first: the Switch makes missing ones itself, with short hitches.
  - Tested (2026-12-15): YoWASP's ready-made Clang only makes WebAssembly. Built our own from their recipe with the
    AArch64 target (`tools/web/build-clang.sh`, about an hour here): one 70 MB `llvm` WebAssembly file with Clang and
    lld. Run under Node's WASI (`tools/web/wasm-cc.mjs`) with the builder's flags, it gives the same machine code as
    native Clang 21 for `hooks.cpp` and two of the game's generated files (6.5 s a file against 3 s, about 570 MB at
    most), and its lld links the whole program to the same NRO bytes in about a second (about 500 MB). So compiling
    and linking in the browser works.
  - The recompiler in WebAssembly (2026-12-15): `rexglue-lite` (`tools/web/rexglue-lite/`, a patch to rexglue 0.15.0
    and a small build). The runtime loads the XEX into a 4.5 GB Xbox address space, which a page can't have, so the
    patch reads the XEX straight into host memory (rexglue's own XEX decoder, laid out as the runtime does) and keeps
    the kernel out (export names only). The import slots are not patched as the runtime does; the output doesn't
    depend on them. Single-threaded, with libc++ built for WebAssembly exceptions (wasi-sdk's has none). Result:
    4.5 MB of WebAssembly, all 457 generated files byte for byte the same as `rexglue codegen` (stamps too), 34 s
    under Node. Natively the same build is also identical, 15 s.
  - Whole game through the browser compiler (2026-12-15, under Node): all 226 files compiled by the WebAssembly Clang
    (LLVM 21.1.4) and linked by its lld give the same NRO program bytes as the builder with Clang 21.1.8. 16.5 min with
    6 at a time on this laptop (12 threads, busy). So the browser Clang can stay at 21.1.4.
  - In JavaScript for the page, each checked against the real thing: the Games on Demand reader (`site/god.mjs`, all
    5,599 files the same as rexglue's unpack, 4 s), the WASI with files in memory (`site/wasi.mjs`, the recompiler
    under it gives the same 457 files), the icon and NRO writer (`site/icon.mjs`, `site/nro.mjs`: the same bytes as
    the Python builder; the whole NRO's sha256 matches). Local paths don't reach the generated code or the program,
    so the page's own paths (/game, /kit) give the same NRO.
  - The page works (2026-12-15), tested in headless Chromium by clicking through it (`tools/web/ui-test.mjs`): pick
    the GoD folder, check, build, save. Downloads 51 MB (kit 28, Clang and lld 22, recompiler 1; `make_web_kit.py`
    puts it in `work/site-dist`). 7 to 8 minutes with 6 workers on this laptop, the browser at most 4.3 GB. The NRO
    has the same sha256 as the scripts' (`0e8c7596...` then; `75bd0181...` with the new port menu, `5ae2413f...` with the Xbox LIVE setting and the 30 fps lock, checked again). The zip (stored, 876 MB) has the NRO and every game file
    the same as rexglue's unpack, without `$SystemUpdate`. Saving to a folder writes with the File System Access API
    (Chrome, Edge); tested into the browser's private storage, since no picker can be clicked headless.
    Fixed then: the page's file system gave each file the time it was loaded, and each worker loads its own copy of the
    kit, so a worker that loaded it a second later found the precompiled header out of date. Loaded files have one fixed
    time now; written ones the time of writing.
  - Firefox 153 (headless, `tools/web/firefox-test.mjs`): the same NRO, 9.5 minutes with 6 workers. It has no folder
    saving, so it gets the zip. Saving to a folder in Chromium: all 5,590 files, the byte count exact.
  - Still open for the website: Safari not tried, a disc image (.iso) as input, the real hosting (GitHub Pages when the repo is
    public; the files are under its limits), fonts from Google (could be served from the site instead).
  - The scripts use the same steps with a normal Clang, so they come first.
  - Started (2026-12-15), in `tools/builder/`: one Python program (`build_pack.py`) for every system, with
    `build_pack.sh` and `build_pack.bat` around it. It unpacks the game, recompiles it, compiles it with Clang 21 (from
    the computer, or downloaded once from the LLVM project), links it with lld and writes the NRO itself (`nro.py`, the
    same bytes as devkitPro's elf2nro and nacptool). No devkitPro needed on the player's computer.
  - `make_kit.py` makes the kit those need from our Switch build: the compiled runtime and port, libnx, the C and C++
    libraries, the headers the game's code includes, the recompiler, a linker script for lld. No game content in it.
  - Linking with lld instead of devkitA64's linker works (libnx's script needs a TLS segment), but is not tried on a
    Switch yet.
  - Shaders: the builder leaves `shaders.bin` out. Ours is made from the game's shaders, so it can't ship, and making
    it on the player's side would mean finding and translating the game's shaders without running it. The Switch
    keeps every shader it compiles in `new-shaders.bin` and loads them on the next start, so only the first time
    each one shows up stutters. The loading picture works already: `nxeart` comes with the game's files.
  - The recompiler isn't in the kit: the builder downloads rexglue's own 0.15.0 release for the player's system
    (Windows x64, macOS ARM, Linux x64 and ARM; checked by sha256). Its output is the same as our build's, all 455
    files (2026-12-15), since our patch doesn't touch the recompiler. Intel Macs have neither rexglue nor LLVM
    releases, so they are not supported. The release zip is 26 MB.
  - libstdc++ and libgcc in the kit are GPL with the runtime exception: the
    release has to say where their source is (devkitPro's GCC).
  - Website look (2026-12-15): three mockups in `site/mockups/` (felt, bedtime story, naughty night); Joey picked
    **felt**: stitched patches on a paper sky, like the game's menus. `site/index.html` is the page in that look; it
    only shows its steps (`?state=0..3`) until the in-browser build is wired in.
- A forwarder with a 39-bit address space and full memory as the recommended way to start it. Starting the homebrew menu
  through a 39-bit game works too. An album start or a title with a smaller address space can't run it: the guest
  memory needs 4.5 GB of addresses in one piece.
- Three cores: the fourth belongs to the system. Only to be looked at again if measurements show the CPU is the limit.
  How reBlue (Blue Dragon) gets the fourth: started from a 39-bit forwarder, it writes the forwarder's NPDM to
  `atmosphere/contents/<forwarder id>/exefs/main.npdm` on its first start, with core 3 allowed; from the next start
  it moves its sound and shader compiling threads there. Through title takeover it stays on three. So "start it once,
  then again" with a forwarder. A candidate for us after the first speed measurements on the Switch.
  Ready on our side (2026-12-15): `output.log` says which cores the process may use, and when the fourth is
  allowed the sound thread goes there (game threads already use every core the process has). Next test: start it
  from a forwarder and read that line. Writing an NPDM ourselves only if that shows we need it.
- Icon (2026-12-15): the builder takes the game's dashboard picture (`nxeslot.jpg` in `nxeart`, 420x320), crops it to
  the whole logo and makes the 256x256 Homebrew Menu icon (`tools/builder/icon.py`, plain Python). The NRO with it
  is byte for byte what elf2nro makes with the same icon. The website can do the same with a canvas.
- NRO without the game's icon, README, MIT license, `LICENSES/` (done: every part in the program, with a table of what
  each does).

### Phase 7: Panic in Paradise
- The same steps for the sequel, reusing the runtime and backend.

## Phase 0 report (2026-12-14)

- **Game:** Naughty Bear Gold Edition, title ID `464F07D8`, media ID `11D21D75`, version 0.0.0.2, built 2010-11-09,
  one disc. Source: a Games on Demand package, which `rexglue vfs dump` unpacks.
- **Title update:** none in the package; its program is version 0.0.0.2 (title ID 464F07D8). The original game got a
  title update in August 2010 (free extra content); Gold Edition came out in 2011 with that and the three DLC episodes
  built in. No later update for Gold Edition was found (2026-12-15), only buyers reporting its DLC achievements don't
  unlock. The DLC episodes are in our files (`ep08` to `ep10` levels, `vo_nar_dlc_*` narration).
- **Code:** one `Default.xex` (20 MB, encrypted, not compressed), no DLLs. 70,756 functions, 8.6 million lines of generated C++.
- **Data:** 826 MB in 5,591 files. 997 `.lu` level and asset packs (502 MB, the game's own format), 4,423 `.xma` sounds
  (287 MB), 162 `.cu` text lists. Voices and text in English, French, German, Italian and Spanish.
- **No video files:** cutscenes are drawn by the game (`*cutscene.lu`), so no video decoder is needed.
- **Vector code:** heavy use of VMX128, which becomes SSE on PC and NEON on the Switch.
- **System calls:** 281 kernel and XAM functions. The biggest groups: files, threads and events, XAM (profile, saves,
  achievements), video setup (`Vd*`), XAudio with XMA, and networking (multiplayer and leaderboards, to be answered
  with "offline").
- Still to find out while it runs: render targets and resolves, texture formats, thread use.

## Status

- Phase 0: done, except for what only shows while the game runs.
- Phase 1: runs on PC. Menus, saving, the first cutscene and Episode 1 all draw and play. One jump table had to be
  corrected by hand. `NBNX_PAD_SCRIPT` plays the game from a script (`pc/src/pad_script.cpp`). Still open: a level
  played to its end, the other episodes, frame timings.
- The recompiled code also compiles for the Switch (Clang 21 with devkitA64's headers), at about 90% of the PC size. Only
  the SDK's platform headers needed a change.
- Phase 2: the whole game links into one 56 MB NRO, with no renderer yet (`nx/`).
  - First run on a real Switch (2026-12-14): startup, modules and logging work. Guest memory failed, because
    `svcMapProcessMemory` refuses plain heap memory (0xd401). It is turned into code data first now.
  - Second run: works. The game runs on the Switch with sound, controller and saves. Startup took 59 seconds, most
    likely from opening all 5,600 files for their sizes; folders are read in one go now (not retested yet). There is a
    loading screen, and the log has times, fps, slow frames, slow reads and memory.
  - Startup, counted on the PC (2026-12-15, a preload library counting file calls): first frame after 1.1 s; until
    the level, the game opens 43 files and lists each of its folders once (about 4,400 entries, `streams` and its
    language folders). On the Switch the listings are `fsDirRead` with sizes, so no file is opened just to learn its
    size. The 5,700 `stat`s seen on the PC are only the PC side of that code. Nothing else to cut from the PC side.
  - On the PC, the same program linked the same way (`nx/tests/static/run.sh`) runs on the port's memory, thread, file and
    module code: menus, the first cutscene, Episode 1 and saving work.
  - On an emulated ARM64 CPU (`nx/tests/arm64/run.sh`): fibers pass, and all 1,756 of the SDK's PowerPC instruction tests.
  - Only a Switch can show: memory mapping (`nx/memprobe` tests it), faults, thread pausing, sound, controllers, speed.
  - Quitting ends the process once no file has been written for a second, as game threads can't be stopped from outside.

## Open questions for the user
1. Toolkit: the work so far uses rexglue-SDK v0.15.0 (the recommended option). Say so if it has to be fully our own.
