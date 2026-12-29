"""Builds the NRO as the installer does, but to record a profile or with one (Clang's profile-guided optimisation).

    python3 tools/pgo/build.py generate <build folder of build_pack.py --keep> <new folder>
    python3 tools/pgo/build.py merge    <file.profdata> <recording.profraw>...
    python3 tools/pgo/build.py use      <build folder of build_pack.py --keep> <new folder> <file.profdata>

The kit (work/kit) and Clang are the installer's; generate also needs DEVKITPRO and LLVM's sources of the same version
(tools/web/build-clang.sh leaves them in work/llvm-wasm/llvm-src). merge puts recordings
together without the names of this computer's folders; the installer's is tools/builder/game_code.profdata (functions' names
and counts, none of the game's code).
"""
import json
import os
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/builder"))
import build_pack as bp  # noqa: E402
import nro  # noqa: E402

KIT = pathlib.Path(os.environ.get("KIT", ROOT / "work/kit")).resolve()
RUNTIME = ROOT / "work/llvm-wasm/llvm-src/compiler-rt"


def recorder(out):
    """LLVM's profile runtime and recorder.c, compiled for the Switch"""
    dkp = pathlib.Path(os.environ["DEVKITPRO"])
    here = [RUNTIME / "lib/profile" / f"InstrProfiling{n}.c" for n in
            ("", "Buffer", "Internal", "Merge", "VersionVar", "Writer")] + [ROOT / "tools/pgo/recorder.c"]
    objects = []
    for source in here:
        o = out / ("pgo_" + source.stem + ".o")
        subprocess.run([str(dkp / "devkitA64/bin/aarch64-none-elf-gcc"), "-O2", "-fPIE", "-march=armv8-a+crc+crypto", "-mtune=cortex-a57",
                        "-mtp=soft", "-ftls-model=local-exec", "-D__SWITCH__", "-DCOMPILER_RT_HAS_ATOMICS=1", "-w", f"-I{dkp}/libnx/include",
                        f"-I{RUNTIME}/include", f"-I{RUNTIME}/lib/profile", "-c", str(source), "-o", str(o)], check=True)
        objects.append(o)
    return objects


def merge(result, recordings):
    """The recordings as one, without the functions that are named by their source file's path on this computer"""
    text = subprocess.run(["llvm-profdata-21", "merge", "--text", "-o", "-", *recordings], check=True, capture_output=True, text=True).stdout
    head, _, rest = text.partition("\n:ir\n")
    records = [r for r in rest.split("\n\n") if r.strip()]
    kept = [r for r in records if "/" not in r.lstrip("\n").split("\n", 1)[0]]
    part = pathlib.Path(result).with_suffix(".txt")
    part.write_text(head + "\n:ir\n" + "\n\n".join(kept) + "\n\n")
    subprocess.run(["llvm-profdata-21", "merge", "-o", result, str(part)], check=True)
    part.unlink()
    print(f"{len(kept)} functions, {len(records) - len(kept)} left out")


def main():
    if sys.argv[1:2] == ["merge"] and len(sys.argv) > 3:
        return merge(sys.argv[2], sys.argv[3:])
    if len(sys.argv) < 4 or sys.argv[1] not in ("generate", "use") or (sys.argv[1] == "use") != (len(sys.argv) == 5):
        raise SystemExit(__doc__)
    mode, made, out = sys.argv[1], pathlib.Path(sys.argv[2]).resolve(), pathlib.Path(sys.argv[3]).resolve()
    out.mkdir(parents=True, exist_ok=True)
    info = json.loads((KIT / "kit.json").read_text())
    shutil.copy2(made / "source-made-from.txt", out)
    for kind, flags in info["flags"].items():  # the kit's own recording gives way
        at = next((i for i, f in enumerate(flags) if f.startswith("-fprofile-use=")), len(flags))
        info["flags"][kind] = flags[:at] + flags[at + 3:]
    if mode == "generate":
        # counts only: the lists of the values seen need memory at run time
        extra = ["-fprofile-generate", "-fprofile-update=single", "-mllvm", "-disable-vp=true"]
    else:
        # pgso: code the recording didn't reach (other levels) is not made small and slow
        extra = [f"-fprofile-use={pathlib.Path(sys.argv[4]).resolve()}", "-mllvm", "-pgso=false"]
    for kind in info["flags"]:
        info["flags"][kind] += extra
    clang, lld = bp.find_clang(KIT, os.environ.get("CLANG", "clang++-21"))
    objects = bp.compile_all(KIT, info, clang, made / "source", out, int(os.environ.get("JOBS", os.cpu_count() - 1)))
    if mode == "generate":
        objects += recorder(out)
    elf = bp.link(KIT, info, lld, objects, out)
    name = info["name"] + (" (recording)" if mode == "generate" else "")
    (out / "naughty-bear.nro").write_bytes(nro.elf_to_nro(elf.read_bytes(), nro.make_nacp(name, info["author"], info["port_version"]), b""))
    print(out / "naughty-bear.nro")


main()
