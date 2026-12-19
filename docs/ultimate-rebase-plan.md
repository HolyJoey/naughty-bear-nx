# Naughty Bear: the rebase on the ultimate base

Naughty Bear Gold Edition (Xbox 360, Direct3D 2.0.9328) moves from its own project (`main` of naughty-bear-nx: our own
rexglue fork, our Vulkan-on-deko3d layer dkvk, our Switch platform layer) onto renut_nx_ultimate_base, as its
rebasing-a-port-prompt.md says. Chosen by the owner on 2026-12-19. The `ultimate` branch started as the base's whole
tree at `a362ebfb` (docs/ultimate-sync.md). `main` stays untouched: it is the reference build every comparison is
against.

## Lineage

Our port shares no code with the base: it was written on upstream rexglue-sdk 0.15.0, with its own Switch layer, its own
renderer path (rexglue's Xenos emulation over dkvk) and its own clang build for the Switch. The base is katamari-nx's tree
(its SDK a rexglue 0.10 fork with nfsmw-nx's Horizon layer, Renut's Direct3D-level renderer on plume's deko3d back end,
devkitA64 GCC). Nothing of the base came from this port, and nothing of ours is in the base.

## What is grafted (this game's own layer)

| Piece | From `main` | Why |
| --- | --- | --- |
| The code generation config | `pc/naughtybear_manifest.toml`: the switch table at 0x82F0550C (sub_82F054C8's state table read on into the next function) and the rest of its entries | The game does not generate right without them |
| The game's file layout | `work/game` (Default.xex, `lu`, `nxeart`, `streams`), never committed | `app/assets` points at it |
| The port menu | `nx/src/port_menu.cpp`: FPS counter, frame rate, rumble, buttons, Xbox LIVE messages | Player features; moved onto the base's `game_menu.cpp` where it has the same item, the rest as this game's items. Its 3D resolution and FSR rows are left behind (below) |
| The loading screen | `nx/src/loading_screen.cpp`, `loading_image.cpp` | Shown while the game starts; checked against the base's `shader_prep_screen.cpp` first |
| The player's folder and settings | `switch/naughty-bear`, `naughty-bear.nro`, `naughtybear.toml` | A player's install keeps working (key table in naughtybear-ultimate-notes.md) |
| The icon | `tools/builder/icon.py`'s icon | |
| The PC test input | `pc/src/pad_script.cpp` (a scripted controller from a text file) | Every PC test here is driven by it; the base has `input_script` in the toml: use that if it does the same |
| Linux build and test scripts | new | The base's scripts are Windows (.bat, .ps1); this PC runs Linux. Written as a handoff for the base |

## What is left behind

| Piece | The base's form |
| --- | --- |
| dkvk (Vulkan on deko3d) and the stand-in | Renut on plume's deko3d back end |
| Our rexglue fork's renderer work (resolves copied on the host, half-size 3D, FSR 1 passes, the scene marks in `nx/src/hooks.cpp`) | Renut's resolves, dynamic resolution and its upscale filters (bilinear, FSR 1, MAKO) at the composite hook |
| Our Switch platform layer (`nx/platform`, `nx/drivers`) | the SDK's Horizon layer (nfsmw-nx's) |
| The clang Switch toolchain and our uam patch | devkitA64 GCC, the base's uam with its patches |
| The memory probe (`nx/memprobe`) | the base's memory governor and reports |
| The web installer (`tools/web`, `site`) | renut_nx_ultimate_installer, made for this game at the end |

To check, piece by piece, before it is left behind for good: SaltyNX support, the crash and fault handlers, the
rumble and button remapping, the Xbox LIVE message toggle. Each one the base has in no form is grafted.

## The base's Katamari layer, which goes

`app/src/katamari_keys.cpp` and its hooks, the Katamari lists and natives (`app/src/cpu/hot`), `app/indirect_promotions.txt`,
`app/indirect_no_cache.txt`, `app/config/hot_edges.txt` and `hot_functions.txt`, `app/src/cpu/hot/localized*.txt`,
`prefetch_ahead.txt`, `silent_stores.txt`, `pgo/` and `pgo-inplace/`, its tomls and `tools/make_katamari_tomls.py`,
`dist/switch/katamari-nx`, its DLC pack list, its shader file records, the HiZ and large-pages addresses in
`app/src/renut_engine/gpu/d3d/hooks/resource.cpp` (`kGameNoLargePagesVa`, `kHiZOwnerVa`).

## Order of work

1. Linux: the SDK, the PC build and the scripts this PC needs (in progress).
2. The Katamari layer out, the game layer in; code generation and post_codegen; the PC build to gameplay.
3. The D3D hooks bound to Naughty Bear's functions at XDK 2.0.9328 (the device layout checked against d3d.h).
4. The calling-convention censuses, built_ptr_scan.
5. The shader package and the Switch build.
6. The censuses and the not-exact work; then the hot functions, natives and the memory predictor.
