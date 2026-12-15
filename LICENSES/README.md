# Licenses of what the port is built from

The port's own code is MIT (`LICENSE` in the root). The program on the Switch also contains the code below, each under
its own license, whose text is in this folder.

| Part | What it does | License | File |
|---|---|---|---|
| rexglue-SDK (with parts of Xenia) | Recompiler and the Xbox 360 runtime | BSD-3-Clause | `rexglue-SDK-and-Xenia.txt` |
| libnx | The Switch's system calls | ISC | `libnx.txt` |
| deko3d | The Switch's graphics API | zlib | `deko3d.txt` |
| uam (with parts of Mesa) | Compiles shaders on the Switch | zlib, MIT | `uam-and-mesa.txt` |
| SPIRV-Cross | Turns shaders into GLSL for uam | Apache-2.0 | `SPIRV-Cross.txt` |
| glslang | Writes the runtime's SPIR-V shaders | BSD-3-Clause and others | `glslang.txt` |
| Vulkan-Headers | The Vulkan interface dkvk offers | Apache-2.0, MIT | `Vulkan-Headers.txt` |
| VulkanMemoryAllocator | Memory of the runtime's Vulkan backend | MIT | `VulkanMemoryAllocator.txt` |
| FFmpeg (the XMA decoder only) | The game's sound | LGPL-2.1 or later | `FFmpeg.md`, `FFmpeg-LGPL-2.1.txt` |
| libmspack (LZX only) | Unpacks the game's compressed files | LGPL-2.1 | `libmspack-LGPL-2.1.txt` |
| Dear ImGui | The port's menu | MIT | `imgui.txt` |
| spdlog | The log | MIT | `spdlog.txt` |
| xxHash | Hashes | BSD-2-Clause | `xxHash.txt` |
| TLSF | A memory allocator of the runtime | BSD-3-Clause | `tlsf.txt` |
| Chewy, Nunito (fonts) | The port menu's lettering | Apache-2.0 (Chewy), SIL Open Font License 1.1 (Nunito) | `nx/src/fonts/` |
| excrypt | The 360's crypto, to read the game's files | BSD-3-Clause | `excrypt.txt` |
| toml++ | The settings file | MIT | `tomlplusplus.txt` |
| SIMDe | The 360's vector instructions on ARM | MIT | `simde.txt` |
| newlib (devkitA64) | The C library | BSD-like, see the file | `newlib.txt` |
| libstdc++, libgcc (devkitA64) | The C++ library | GPL-3.0 with the GCC Runtime Library Exception | `GPL-3.0.txt`, `GCC-runtime-library-exception.txt` |

The renderdoc header (MIT) and stb_image (MIT) are used by the runtime's source too.

FFmpeg and libmspack are LGPL and linked statically. The LGPL asks that users can link the program again with a changed
version of those libraries. They can: every player builds the program from the parts in the release, with the build
scripts, and can swap in their own.

The recompiler uses a PowerPC disassembler from GNU binutils (GPL). It is part of the recompiler tool only, not of the
program on the Switch.

## The builder website

The website (`site/`) runs these in the browser, as WebAssembly. They make the program; none of them is in it.

| Part | What it does | License | File |
|---|---|---|---|
| LLVM: Clang, lld, libc++, libc++abi, libunwind | Compiles and links for the Switch | Apache-2.0 with LLVM exceptions | `LLVM.txt` |
| wasi-libc (with parts of musl and cloudlibc) | The C library of those tools | Apache-2.0 with LLVM exceptions, MIT, BSD-2-Clause | `wasi-libc.txt` |
| rexglue-lite: rexglue-SDK's recompiler with our patch | Recompiles the game's code | GPL-2.0-or-later as a whole (BSD-3-Clause rexglue with the GPL binutils disassembler) | `rexglue-SDK-and-Xenia.txt`, `GPL-3.0.txt` |

The source of rexglue-lite is rexglue-SDK 0.15.0 (github.com/rexglue/rexglue-sdk) with `tools/web/rexglue-lite/`
(the patch, the build file and the small `main.cpp`); `tools/web/build-rexglue-lite.sh` builds it. Clang and lld are
LLVM 21.1.4 built from YoWASP's recipe (github.com/YoWASP/clang, ISC) by `tools/web/build-clang.sh`.

The page's fonts are in `site/fonts/` with their licenses: Chewy (Apache-2.0), Nunito and IBM Plex Mono (SIL Open Font
License 1.1).
