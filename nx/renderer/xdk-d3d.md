# The XDK Direct3D library in Default.xex

Notes for phase 4b (our own renderer at the level of the game's Direct3D calls). Everything here was found in
Naughty Bear's own code: by reading the recompiled functions and by counting calls in the first level on the PC
(`NB_EXTRA_SOURCES` adds a hook file to the static build: `tools/make_call_counter.py`, `tools/frame_graph.cpp`). Addresses are the game's; offsets are bytes into the
D3D device (`D3DDevice`, at guest 0x4000C080 in a run) or into a D3D object.

The library is linked into the game between about 0x82F20000 and 0x82F50000 (816 functions). Its layout of the
device differs from other games' XDK versions (MCLA's has its render targets at 0x3098, ours at 0x3148), so this map
is ours alone.

## How it works

The setters only write into the device and set a dirty bit; nothing reaches the GPU until a draw (or a clear,
resolve, ...) flushes the dirty state into the command ring as PM4 packets. So at a draw the device holds the whole
state: a copy of the GPU's constant registers and many other registers, plus pointers to the bound objects.

- Dirty bits: 64-bit words at +16, +24, +32.
- Command ring: write pointer at +48, end at +56 (sub_82F3BF20 makes room).
- Many functions lock the object they replace with the current fence: +10908 (fence), +10912 (mask), +13732/+13736
  (a list of pending objects, sub_82F35AB0 grows it).

## Device

| Offset | What | Written by |
|---|---|---|
| 0x0480 + 24·i | texture fetch constants (6 words each; vertex fetch constants in the same block) | SetTexture, SetStreamSource |
| 0x0780 | vertex shader float constants, 256 × 16 bytes | sub_82F2E100 (SetVertexShaderConstantF) |
| 0x1780 | pixel shader float constants, 256 × 16 bytes | sub_82F2E1D8 (SetPixelShaderConstantF) |
| 0x2790 | bool constants, one bit each | sub_82F2E310 |
| 0x2880 + 4·(reg − 0x2000) | render backend registers (0x2001 RB_COLOR_INFO, 0x2002 RB_DEPTH_INFO, 0x2003-5 RB_COLOR1-3_INFO) | SetRenderTarget, ... |
| 0x2ED8 | set by sub_82F2E828 (likely the vertex declaration) | sub_82F2E828 |
| 0x3144 | index buffer (set and cleared around every indexed draw) | sub_82F29898 (SetIndices) |
| 0x3148 + 4·i | render targets 0-3 | sub_82F2A030 (SetRenderTarget; sub_82F2A658 jumps there) |
| 0x3158 | depth stencil surface | sub_82F2A380 (SetDepthStencilSurface) |
| 0x315C + 4·i | vertex buffers (streams) | sub_82F29778 (SetStreamSource: stream, buffer, offset, stride) |
| 0x31B0 + 4·i | textures | sub_82F2C640 (SetTexture: stage, texture) |
| 0x3218-0x3224 | viewport as floats; 0x3234-0x3240 the integer rectangle | sub_82F29630 (SetViewport) |
| 0x3244 | vertex shader | sub_82F2E498 (SetVertexShader) |
| 0x3248 | pixel shader | sub_82F2E658 (SetPixelShader) |
| 0x3268-0x3274 | render targets as last flushed (compared by Clear) | |

## Objects

D3D resources start with the usual header (Common, ReferenceCount, Fence, ReadFence, Identifier, BaseFlush, 24
bytes).

- Texture: the GPU fetch constant (6 words) at +28: word 0 bits 22-30 pitch / 32, bit 31 tiled; word 1 format (bits
  0-5) and physical address (bits 12-31); word 2 width - 1 (bits 0-12) and height - 1 (bits 13-25).
- Surface: RB_SURFACE_INFO (pitch in bits 0-13) at +24, RB_COLOR_INFO / RB_DEPTH_INFO (EDRAM base in bits 0-11) at
  +28, size in EDRAM bytes at +44 (1360 x 736 x 4 for the 1280x720 targets).
- Index buffer: address at +24, size at +28.

## Calls per frame (first level, PC, 13 fps)

| Function | Per frame | Is |
|---|---|---|
| sub_82F38D78 | ~890 | DrawIndexedVertices (device, primitive type, ...) |
| sub_82F383D0, sub_82F388E8 | ~160 each | DrawVertices |
| sub_82F398F0 | ~23 | Resolve (flags, source rect, destination texture, point, level, slice, clear color, f1 = clear Z, ...) |
| sub_82F2A030 | ~33 | SetRenderTarget |
| sub_82F27078, sub_82F29C98 | ~1000 | part of every draw's setup (check the render targets against the last flushed) |
| sub_82F2C640 | ~960 | SetTexture |
| sub_82F2E100 / 82F2E1D8 | ~3600 / ~4200 | shader constants |
| sub_82F3B498 | ~57 | runs a list of command buffers (PM4 INDIRECT_BUFFER per buffer) |
| sub_82F47608, sub_82F33AE8, ... | 1 | per frame (swap path) |

Draw packets the library writes itself: DRAW_INDX in sub_82F37EF0, 82F383D0, 82F38988, 82F38D78, 82F26E28;
DRAW_INDX_2 (vertices inline in the ring) in sub_82F22F78, 82F230D0, 82F2FD48, 82F344B0, 82F3CF28, 82F46D30.

The game's own code writes a few packets too, about once a frame each (sub_82AFA460, sub_82AFF698, sub_827A84D8,
sub_827A2B48, sub_82457410, sub_8245F3C8, sub_8310B8F0): these bypass the library and need handling one by one.

## One frame of the first level (frame 2500 on the PC)

Logged with a frame graph hook file (render targets, depth, resolves, swap, draws through the three draw
functions; full-screen passes draw through the DRAW_INDX_2 functions and don't show in the counts).

1. Scene: RT0 1280x720 (EDRAM base 782, 8_8_8_8) and depth (base 0, 24_8): 843 draws. Resolve depth (flags 0x14) and
   color to 1280x720 textures.
2. A 640x360 target (base 216) with depth: resolves, 3 draws, two 160x96 resolves.
3. Back on the scene targets: 54 draws, color resolved again.
4. Blur chain on small targets (320x180, 352x200, 160x90): about 10 resolves.
5. Composite into the back buffer (RT0 0x40007090, 1280x720), resolved twice to the front texture 0x400070D0.
6. Depth resolve again, two 320x184 passes.
7. UI: 308 draws on the back buffer, resolve to the front texture, swap (sub_82F33AE8).

About 22 resolves and 12 render target changes a frame. For half-size 3D: steps 1-4 at half size, FSR where the
composite (5) reads the scene, the UI (7) at 720p.

## Step 2, first part: resolves without EDRAM (2026-12-16)

`gpu.xenos.host_resolve_copy` (on for the Switch): a resolve of a 1x 8_8_8_8 color target blits the host render
target's rectangle into an image kept for the destination address (BGRA when the resolve swaps red and blue, so
its bytes are what memory would hold), and the texture cache copies a texture of the same address, size, format and
endianness from that image instead of untiling memory. Before, each resolve was an EDRAM dump, a copy into tiled
guest memory, and an untiling load. A destination resolves both ways until 3 texture loads matched; a texture that
reads its memory any other way, or a CPU write there, sends it back to the old way. In the first level about 93% of
the color resolves skip memory; the depth resolves (24_8) and resolves spanning two render targets still go the old
way. Over the stand-in a level frame has 55 compute dispatches instead of 71, and 14 more render pass starts and 41
more barriers (the blits). The picture on the PC's GPU matches.

## Step 2, second part: half-size 3D (2026-12-17)

`gpu.xenos.half_size_scene` (on for the Switch, needs `host_resolve_copy`): the scene's render targets are host
images of half width and height, and their resolves scale back up into the kept images. The HUD stays 1280x720.

- The game side (`nx/src/hooks.cpp`) marks the scene: SetRenderTarget and SetDepthStencilSurface set bit 12 of the
  RB_COLOR_INFO / RB_DEPTH_INFO word the surface keeps at +28 (unused by the GPU; Direct3D copies the word into the
  registers, so the mark reaches the runtime in order with the draws). Marked: 1280-wide 1x color surfaces except
  the back buffer (render target 0 at the last resolve before a swap), and 1280-wide 1x depth surfaces.
- The runtime: a draw is half size when a color target it uses is marked, or, with depth alone, when the depth is
  marked; only for targets at least 1280 wide (the game reuses its depth surface for its 320x184 passes) and only
  until the first draw into an unmarked full-width color target in the frame (the composite into the back buffer):
  the HUD after it has stencil masks in the scene's depth and stays full size. The render target key has a half_size
  bit; images, framebuffers, the viewport, the scissor and resolve clears are halved.
- The game draws stencil masks over the scene's depth as 640x360 with 4x MSAA, one sample to each 1280x720 pixel.
  For the half-size target that is one pixel to each pixel, so these draws go into it at 1x with the viewport as it
  is.
- Color moving between a half and a full size target at the same EDRAM place (the back buffer after the scene) is a
  scaling blit; other transfers with half-size targets are dropped (the transfer shaders work at full scale).
- Depth resolves from a half-size target: a compute shader (`shaders/host_resolve_depth.cs.glsl`) writes the depth
  as 32-bit floats into a buffer, copied into an R32F image kept for the destination, which 24_8 depth textures load
  from. Memory isn't written for half-size resolves.
- On the PC's GPU the level picture matches the full-size one apart from softness and a jagged bright rim on the
  bear's fur edge. Not tried on a Switch yet.
- FSR 1 (`gpu.xenos.half_size_fsr`, on): resolves from half-size color targets are upscaled by EASU and sharpened by
  RCAS (`shaders/fsr_easu.cs.glsl`, `shaders/fsr_rcas.cs.glsl`, written after AMD's MIT-licensed FSR 1), two compute
  passes through a scratch buffer copied into the kept image, instead of a bilinear blit. Much closer to the full-size
  picture; edges are a little over-sharpened. Over the stand-in a level frame has 25 compute dispatches (71 before
  any of this).
- First Switch test (2026-12-17, after the blit fix): Full and Half barely differ in fps, so the level isn't held back
  by the number of pixels drawn; look at the per-draw cost (about 1700 draws) and the CPU next. FSR's sharpening makes
  the picture look worse on the Switch's screen. Nothing changed yet.
- The port menu changes these while the game runs ("3D resolution", kept apart for handheld and docked and applied
  when the Switch changes mode: Full / Half, FSR / Half; "FSR sharpness": Off / Low / Normal / High; "Fast resolves":
  `host_resolve_copy`, which half size needs). So the runtime always makes the pipelines and gives color targets
  transfer usage, whatever the settings at start.
- Debugging: `REX_TRACE_HALF=<draw>` logs target changes, transfers and resolves for 4000 draws from that one;
  `REX_LOG_HALF=1` counts draws per target combination; `REX_NO_HOST_DEPTH=1` turns the depth copy off.
