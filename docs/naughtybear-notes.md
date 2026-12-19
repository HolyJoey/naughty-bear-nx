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
