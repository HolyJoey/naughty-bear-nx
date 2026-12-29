# Naughty Bear on the ultimate base: notes

Naughty Bear Gold Edition, title 464F07D8, Direct3D and the rest of the XDK at 2.0.9328 (tools/xex_info.py). The game
files are the owner's own, at `app/assets` (a link to the main project's `work/game`), never committed.

## Code generation

- First run (2026-12-19): six "target not in any function", small functions reached only by a tail jump; declared in
  `app/config/renut_funcs.toml` with what each does. The switch table at 0x82F0550C comes from the main project's
  manifest (`app/overrides.toml`).
- 20 "Unexpected float16_4 pack instruction" warnings, 0x82E7AC54 to 0x82E7B7E0: every one is vpkd3d128 type 5
  (float16_4), mask 3, shift 0. The generator writes mask 2's form; mask 3 differs from mask 2 only at shift 3 (the
  main project's tested PackD3D in its rexglue fork, `include/rex/ppc/vmx.h`), and both truncate the same way. Harmless.
- Off until this game's audit: non_volatile_as_local, elide_lr_stores, non_argument_as_local (they need
  tools/read_before_write.py, tools/non_argument_audit.py and the game's setjmp / longjmp addresses).

## Linux

The base is built and tested on Windows. This PC runs Linux (Debian, clang 21), so `tools/linux/` holds the Linux forms
of the scripts this port uses. The SDK configures with the linux-amd64 preset and `-DSDL_X11_XSCRNSAVER=OFF
-DSDL_X11_XTEST=OFF` (those two dev packages are not installed), with clang-21; it needs libx11-xcb-dev.
- The PC build (`tools/linux/build_pc.sh`): clang 21 with `-march=x86-64-v2` (the SDK's SSSE3 code, as the base's
  pc_env.bat), Vulkan, no Tracy. It needs Debian's python3-xxhash, python3-pil and python3-numpy, the system
  glslangValidator (`BANJO_GLSLANG_VALIDATOR`), and DXC's Linux build in
  `app/thirdparty/reblue-XenosRecomp/thirdparty/dxc-bin/` (dxc-linux, libdxcompiler.so, libdxil.so from renderbag/dxc-bin
  at the commit XenosRecomp pins; git-ignored). The path setup wizard has no folder dialog on Linux.
- The Switch build (`tools/linux/build_switch.sh`): devkitA64 from `DEVKITPRO` (default: the main project's
  work/devkitpro), the base's toolchain file.

## Renut's hooks
- Naughty Bear's D3D9 is 2.0.9328 QFE 0 (the XEX's library list). The 329 hooks the base has at Beautiful Katamari's
  addresses were moved by `tools/renut_hook_map_naughtybear.py` (the hand map `tools/renut_hook_map_naughtybear.txt`,
  the render and sampler state tables at 0x8330C790 / 0x8330CC50, signature leads checked by size) and
  `tools/renut_hook_remap_naughtybear.py`; `tools/renut_hook_place_naughtybear.py` places the rest (its "Second pass").
  Each hook line names its evidence. `tools/fn_facts.py` and `tools/ppc_abs_refs.py` read the generated code and image.
- Left unhooked (each line says why): DrawIndexedTessellatedVertices, BeginRingManual (inlined),
  RingBufferDeviceAllocate, SetSurfaceClip, SetScreenExtentQueryMode, GetMaxMipLevels, BlockSizeOfGpuFormat,
  SetTexture_Inline, and the hooks katamari-nx had no counterpart for.
- The device layout is ssasr-nx's (ChanseyIsTheBest/ssasr-nx f96b8fa1, Sonic & SEGA All-Stars Racing, the same XDK),
  taken by `tools/apply_ssasr_layout.py` from its `(ssasr-nx: old->new)` tags. Each value checked here agrees with a
  field Naughty Bear's D3D functions use (index buffer +0x3144, targets +0x3148, shaders +0x3244 / +0x3248, viewport
  +0x3218, predication +0x3254, presentation surfaces +0x3AB8, swap count +0x4180, side buffer +0x4228, ...).
- Game data addresses, Naughty Bear's own: the format table 0x822DFD98, the Hi-Z owner 0x833C988C, XPhysicalAlloc's
  no-large-pages flag 0x833CE608, the global qword 0x8330CE78, the VdGlobalDevice slot 0x8200064C, the full viewport
  0x82308380.
- Naughty Bear's levels use predicated tiling (two tiles); BeginTiling 0x82F37138 / EndTiling 0x82F37798 take the
  full argument form.

## First PC runs on the ultimate base (2026-12-19)

- `tools/linux/run_pc.sh <name> <seconds> [--key=value ...]`: muted and minimized, a capture every `EVERY` seconds, into
  `out/pc_runs/<name>/`. It points `LD_LIBRARY_PATH` at `sdk/out/linux-amd64` (the app build does not copy
  `librexruntime.so` next to `renut`). On this desktop (Hyprland, Xwayland) the X display that answers is `:5`, so
  `DISPLAY=:5`; Renut needs X11 (plume's Vulkan surface is xlib).
- `--renut_vsync=false` for minimized runs: the compositor gives a hidden window about one frame a second, and the
  render thread waited in the swapchain acquire (0.5 fps). With it off the game holds its own 30 fps.
- `--input_script`: separate presses with `;` (the command line keeps a string only up to its first comma). In zsh
  write `${t}:A`, not `$t:A` (`:A` is a path modifier there). Into the first level:
  `70:START` then `A` every 3 s from 76 to 200, `--input_script_sticks=210`.
- The first run stopped on a call to 0x8312A720, a function this code generator did not make: 1068 such functions
  (code in gaps between its functions) are declared in `app/config/renut_funcs.toml`, from the main project's list.
- Shaders: 68 containers in `default.xex`, the rest come from runs (`shader_capture/`, merged with
  `tools/renut_shader_dump.py --dumps`, then a rebuild): 394 after four rounds, title screen and first level. Three
  vertex shaders read BLENDINDICES1, which had no input location: `RENUT_VERTEX_INPUT_BLENDINDICES1` (shader_common.h,
  location 29, on here).
- Result: logos, title, menus and the first level drawn on the PC, 30 fps, no draws skipped, no errors in 5 minutes.

## Switch settings and the DKSH cache (2026-12-19)

- The final composite: `B656D5642CA0A427` (draw log, `--banjo_renut_diag_draw_log_s=230` in the first level): the
  bloom and depth-of-field composite, the last full-screen draw before the HUD. `banjo_renut_smaa_after_ps` names it;
  the PC run with it had SMAA on every gameplay frame (300 in 10 s), none in the menus, 30 fps as before.
  `banjo_renut_composite_after_ps` and `banjo_renut_ui_follow_ps` empty (no copy after the HUD, a resolve only).
- MSAA 1x (the base's default) with SMAA, in both tomls; 2 or 4 in `naughtybear.toml` to try.
- The DKSH cache: `tools/deko3d_variant_cache.py --list app/out/pc/pipeline_list.bin`, then `--generic --merge` that:
  1581 variants, 13 MB, 0 failed. Its file goes next to the NRO as `deko3d_shaders.bin` (compiled from the game's
  shaders: never committed). Remake it after a new shader package.
- The deko3d host tools on Linux: SPIRV-Cross from the main project's `work/SPIRV-Cross`, uam from
  `app/thirdparty/uam`, both with clang into `out/deko3d_tools`; then `tools/linux/switch_shaders.sh`.

## From the first port: Xbox LIVE hiding, the menu, a loading spinner (2026-12-19)

- `app/src/naughtybear_live.cpp`, always on (no setting): the main project's three hooks. `sub_82B63988` (a package
  piece unpacked) blanks "Not connected to Xbox LIVE" and the leaderboard sign-in text with spaces; `sub_829DF6C0`
  (a `$$key` looked up) sees `$$sharedmenu_trc_leaderboards_disclaimer`, and the pad filter
  (`rex::input::SetStateFilter`) presses A in 0.1 s pulses, up to 3 s, until `sub_8259BD38` (PopUserPrompt).
  The last two are only called through the dispatch table, so the hooks reach them without call-site changes.
  PC run: both texts hidden, the prompt answered, the HUD clean.
- The game menu (the base's) is the port settings menu now: `input_menu_combo_also = "MINUS"` opens it with − alone
  (one button allowed there now, and never passed to the game), − or B close it, an FPS counter row, a dot under the
  chosen row's value for each choice, and the arrow of a change nudged out. `game_menu_test_s` opens it by itself
  for PC screenshots.
- `app/src/loading_indicator.cpp`: a gold spinner and "Loading" in the corner until the game's first frame, and
  whenever it stops presenting for 0.7 s (drawn over the last frame by the overlay's stall present).
- The console's log: `log_file = "sdmc:/..."` wrote nothing; without it the log goes to `logs/` next to the NRO.
- The menu's look is the first port's (`menu_style = "Felt"`, the default; `Classic` gives the base's green window back):
  the red felt patch with stitches, "Port options" on a yellow patch in Chewy, Nunito for the text (`app/fonts`, with
  Roboto and the console's fonts merged under it for other languages), a star by the chosen row, the values on pills
  (green On, dark Off, blue the rest) between gold chevrons, a dot per value, and the D-pad, A and B as the game's
  prompts. The colour, font and opacity rows are the Classic look's and are hidden in Felt.
- One player's controls only (the P2 to P4 tabs dropped: Naughty Bear has no second player); the tab is "Controls".
- The FPS counter: `fps_counter_style` Game (the first port's light green felt patch, "30 fps" in Chewy) or Basic (the
  base's box with the CPU and GPU times), `fps_counter_position` TopRight (the first port's), TopLeft, BottomLeft or
  BottomRight; both rows in the menu under FPS counter, which is live now (Fps.h follows `banjo_show_fps`).

## The base's two commits of 2026-12-19 and four cores (2026-12-19)

- The base's a362ebfb..4618885 (ports 977-987) taken in: game-code idea 6 (`call_reloads.py`) on again (443 guest
  reloads after calls forwarded in this game's code), the wider generic shader variant (fewer compiles on the console),
  the smaller NRO, the device AddRef offset, the Windows suspend counts, the relative `.incbin`. `app/config/hot_functions.txt`
  kept as ours (empty until this game's own PGO run).
- Four cores: `banjo_forwarder_program_id = "auto"`. Started from a forwarder of this NRO (Sphaira's, or any id outside
  01...), the game writes `sdmc:/atmosphere/contents/<id>/exefs/main.npdm` (CPU 0-3, 39-bit); the forwarder's next
  start gets the fourth core. `banjo_system_core = 1`: audio, XMA and the mixer on core 3.

## The shader screen in the felt look (2026-12-20)

- The "Preparing shaders" screen at the first start is drawn in the menu's felt look (`blur::DrawFeltShaderPrep`,
  game_menu.cpp): "Stitching things up" on a yellow patch, a red patch with two sewing buttons, a blue strip on it where
  a yellow thread is sewn by a needle as far as the preparation has come, the count, the percent on a green patch (as
  the FPS counter's) and a star. The Classic look keeps the base's bar. The FPS counter is not drawn over it.
- `shader_prep_test_s = N` shows the screen for N seconds with a made-up count (on the PC too) to look at it.

## The menu on tabs, fewer rows, defaults (2026-12-20)

- The settings on two tabs: Game (language, frame rate, the FPS counter's three rows, rumble, Xbox layout, the menu's
  buttons, four cores) and Graphics (each mode's resolution and dynamic resolution, anti-aliasing, upscaling, MSAA,
  frame generation); then Controls (the button mapping) and Achievements. `game_menu_test_tab` steps through the tabs
  in the PC test.
- Rows taken out: Brightness (the game's gamma ramp is not applied in this port, so it changed nothing), the sideways
  Joy-Con and its stick, the right stick as a racing game's throttle, frame generation's flow scale and frame sizes.
  MAKO's sharpness shows only while MAKO is the upscaler.
- Defaults: full resolution in both modes (1280x720 handheld, 1920x1080 docked) and dynamic resolution off in both;
  the FPS counter off, Game style, top right. "Docked" for "TV" in the English rows.
- Dynamic resolution needs no restart on the Switch: it is taken when the menu closes (the render targets are made
  again then); only the PC's back ends read it at start.
- The player's file (`app/naughtybear_switch.toml`) keeps no sideways Joy-Con lines and one player's mapping.

## The - button: a tap is the game's, a hold opens the menu (2026-12-20)

- `input_menu_combo_also = "MINUS"` held 0.5 s opens the menu; a shorter press reaches the game when it is let go (for
  0.12 s): the tutorials' "Do you want to know more?" prompts want the 360's Back, which the menu kept before.

## The crash in 10-4, seen once

The game's physics asked whether two bodies may touch, and the pointer to one of them led to memory the game never had. The
cause isn't known; many later runs of 10-4 went well. Not it, as far as tests show: two threads changing the physics list,
a full list, too little memory. The port checks both bodies first: if one isn't there, the two don't touch, the game goes on, and
the log gets both in lines with `[physics]` (`app/src/naughtybear_physics.cpp`). A log with such a line is worth sending in.

## Console fixes of 2026-12-20

- The crash in the first level after the gate (twice): the device's segment buffer at +0x3500, which the game's
  unhooked D3D code writes after a KickOff, was never set up by this CreateDevice (size 0, write pointer 8, limit
  0xFFFFFFFC): the game wrote upward from guest address 0 and faulted at 0x00200000. It is pointed at the ring sink at
  every KickOff (`RewindSegmentBuffer`, hooks/device.cpp).
- The corner TV that shows the other bears: the screen went black but for that view. Its frames end with EndTiling
  and pResolveRects holding only the TV's rect (sub_82F37798 resolves each array rect to its own place); the renderer
  resolved the whole tiles instead. EndTilingImpl (hooks/draw.cpp) takes the rects now; seen working on the console.
  (The scissor-limited clear, `renut_clear_scissor`, was the first guess and stays: D3D's clear keeps to both.)
- The Xbox LIVE prompt is no longer seen: the display keeps its last frame while it is answered
  (`RenutHoldPresentation`, present.cpp), and A goes down from the first read.
- Frame generation: no longer off with the frame cap at 30 (the game's rate, what x2 wants); Off / On (2x) in the menu,
  Quality mode by default (`renut_lsfg_performance = false`), the cache only from the game's `lsfg/Cache`
  (`renut_lsfg_folder = ""`). It needs a Lossless.dll: up to Lossless Scaling 3.2.2 it has SPIR-V shaders, 3.3.0 has
  only DXBC, which the base converts since its port 1120 (lsfg_dxbc.cpp). The website asks for it (site/lsfg.mjs, the same test). Its state is in deko3d.log ("lsfg: ... real fps, ... shown").
- The FPS counter (Game style) and Status Monitor (SaltyNX) count the generated frames too
  (`RexSwitchPerfGeneratedFrame`, switch_perf.cpp; the profiler's "game N fps" stays the game's own).
- The game waits between two frames while the port menu is open (`renut_menu_pauses_game`, hooks/draw.cpp).
- The tiles: "Naughty Bear" 0.2.0, and "Naughty Bear (PGO recording)" for the instrumented build. The card's folder is
  `switch/naughty-bear` with `naughty-bear.nro`.

## The base's ports 988 to 2099 (2026-12-29)

LAST = 4618885 (port 987), NEWEST = 4ed568f (port 2099): every commit between, merged in one step; the base's docs, its library of natives
and Katamari's own files are not in this repository.
- Layout: what the base named in ports 1099 to 1106 has this game's places (XDK 2.0.9328). Read in the game's code: the vertical blank's
  callback and count at 0x4170 / 0x4174 (its handler, sub_82F335xx), EndTiling's clear depth and stencil at 0x3450 / 0x3454. The tiling
  block has 8 bytes between the flags and the clear colour that Katamari's has not (d3d_native.h's assertion says so).
- The scissor of `renut_clear_scissor` is asked in draw.h's ReadClearViewport now, and only read when the scissor test is on.
- The port menu has the base's pages, drawn in felt: Game (frame rate, FPS counter, camera), Graphics (resolution and upscaling,
  anti-aliasing, frame generation), Controls (buttons, sticks, rumble), System, Achievements. One player's buttons. Not rows here:
  brightness, sideways Joy-Con, the right stick as a throttle, LSFG's 25 x2 and 20 x2 and its sizes. MAKO's sharpness and TAA's rows show
  only while those are chosen. SMAA stays the default anti-aliasing (the base's is CMAA2 for Katamari).
- Unchanged: thread priorities, no APM or clkrst, one frame of `Off` or 30.
- uam changed: the new one is built in `out/deko3d_tools_new` (`RENUT_DEKO3D_TOOLS` names the folder for the tools), as another project
  uses the old folder.
- The PC build on Linux needed the generated header's plain address form (pch_h.inja): the other one is ARM's instructions.
- Two things that were silent, both from tables the program finds by their section's name: GCC 15.2 gives an `extern "C"` variable in an
  unnamed namespace a C++ name (cvar.cpp: the settings table was dropped, every key of the toml ignored), so the names are said to the
  assembler; and LLVM's linker drops such tables unless told (`-z nostart-stop-gc`, make_kit.py): the settings, the copies in place and
  the reads the crash handler lets pass. `nm <elf> | grep __start_rex` must show addresses for all of them, no `w` or `U`.
- Clang refuses `(*)[]` in an asm operand (tools/batch9): `(*)[REX_ALL_GUEST]`.
- The machine copies, for the first time (the lists were empty since the start of this port): app/src/cpu/hot/localized_bulk.txt (156
  functions), app/config/hot_functions.txt and hot_edges.txt, made from the recording of real play
  (tools/builder/game_code.profdata; tools/pgo_activity.py reads Clang's too): 100 functions do 80 % of the game's work. Checked on the PC:
  219 million calls compared, 156 of 156 reached, one difference, in r4 of sub_82AB8A58: there the generated original has a 48 byte memcpy
  that leaves r4 as it was, the copy leaves it as the console does; nobody reads it. The run with garbage in the dead registers is clean.
  tools/copy_writeback_check.py names sub_82C863B0 r7: a false alarm (the member stores it to the context through `t_r7`).
- A recording keeps the functions of their own file now (`-static-func-full-module-prefix=false`): without that the copies had no counts.
- An emulator test of the installer's kind of NRO needs the installer's deko3d_glsl.bin (tools/builder/shaders.mjs), not the everyday one:
  with that one no shader is known and the screen stays black.
- The hooks of the port itself call the original through `REX_EXTERN(__imp__sub_X)`, never `extern "C" REX_FUNC(...)`: the game's code takes the
  registers' place from x27 now, and the hook's compiler may use x27. `tools/fixed_ctx_check.py <elf> --objdump <objdump>` must say 0 and 0.
- The render thread is on by default here (`renut_direct = false`): on the Switch 1 to 2 fps more than without it, and without it already
  slightly more than the version before the sync (the user's test, 2026-12-29). A row on the menu's System page changes it.
- Holding - opens the port menu (`input_menu_combo_also = "MINUS"`). The base's port 1471 looks at the menu's buttons only with two or more
  down, so the hold was lost with the sync; PressedButtons asks for mode 3 as well. After a sync, press it in the emulator.
