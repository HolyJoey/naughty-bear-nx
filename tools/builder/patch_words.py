"""The words of the port's own source code, one a line: what patch_make may put into the patch.

    python3 tools/builder/patch_words.py <file>

From the tools that optimise the code and the headers and sources they write calls into: never from anything made from the
game (app/generated, app/config's lists of the game's functions, shaders). Numbers of more than three digits and names
with an address of the game in them don't count as ours, wherever they stand."""

import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
SOURCES = ("tools/*.py", "sdk/include/*.h", "sdk/src/core/*", "sdk/src/codegen/*", "sdk/resources/templates/*", "app/src/cpu/*.h", "app/src/cpu/*.cpp")


# Numbers of ours that are longer: masks and page numbers of the store cards, written in prefetch_ahead.py and store_cards.py
NUMBERS = {"0xfffffffffffff7ff", "0xfffffffffff7ffff", "0x9FFFEu", "0x7EFFFu"}


def main():
    files = subprocess.run(["git", "-C", str(ROOT), "ls-files", *SOURCES], capture_output=True, text=True, check=True).stdout.split("\n")
    words = {str(n) for n in range(1000)}
    for name in files:
        if name:
            words.update(re.findall(r"\w+", (ROOT / name).read_text(encoding="utf-8", errors="ignore"), re.A))
    ours = sorted(w for w in words if w in NUMBERS or not re.search(r"8[23][0-9A-Fa-f]{6}", w) and not re.fullmatch(r"\d{4,}\w*|0[xX][0-9A-Fa-f]{4,}\w*", w))
    pathlib.Path(sys.argv[1]).write_text("\n".join(ours) + "\n")
    print(f"{len(ours)} words of {len(files)} files")


if __name__ == "__main__":
    main()
