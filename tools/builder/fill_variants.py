#!/usr/bin/env python3
"""Fills up shader_variants.txt: every light setting and both screen modes of each form that is in it.

    python3 tools/builder/fill_variants.py <the translated GLSL's folder> [--check]

A run only asks for what it draws. Two things in the forms don't depend on the shader but on where it is drawn:
- constants 1128 to 1134, how many lights reach the object: four settings, each with one more on;
- constant 926's bit 31: set at 1280x720 (handheld), clear at 1920x1080 (docked, and what an emulator run has).
So a form seen with one setting gets the others too. Shaders with the same GLSL share their forms: listed once.
"""
import pathlib
import sys

LIST = pathlib.Path(__file__).resolve().parent / "shader_variants.txt"
LIGHTS = ("1111000", "1111100", "1111110", "1111111")
FIRST_LIGHT, MODE = 1128, 926


def write(spec):
    return ",".join(f"{k}={v}" for k, v in sorted(spec.items()))


def forms(spec):
    lights = "".join(str(spec.get(FIRST_LIGHT + i, "-")) for i in range(7))
    for setting in LIGHTS if lights in LIGHTS else (None,):
        one = dict(spec)
        if setting:
            one.update({FIRST_LIGHT + i: int(c) for i, c in enumerate(setting)})
        yield one
        if MODE in one:
            yield {**one, MODE: one[MODE] ^ 1 << 31}


def main():
    glsl = pathlib.Path(sys.argv[1])
    lines = LIST.read_text().splitlines()
    text = {}
    seen, out = set(), []
    parsed = []
    for line in lines:
        name, _, constants = line.partition(" ")
        text.setdefault(name, (glsl / f"{name}.glsl").read_bytes())
        spec = {int(k): int(v) for k, v in (c.split("=") for c in constants.split(",") if c)}
        parsed.append((name, spec))
    # What is listed stays first and in its order
    for name, spec in parsed + [(n, f) for n, s in parsed for f in forms(s)]:
        key = (text[name], write(spec))
        if key not in seen:
            seen.add(key)
            out.append(f"{name} {write(spec)}")
    print(f"{len(lines)} forms listed, {len(out)} filled up")
    if "--check" not in sys.argv:
        LIST.write_text("\n".join(out) + "\n")


if __name__ == "__main__":
    main()
