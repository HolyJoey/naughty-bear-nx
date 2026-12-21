"""Builds Naughty Bear for the Switch from your own copy of the game.

    python3 build_pack.py <game> [--out <folder>] [--jobs <n>] [--clang <clang++>] [--keep]

<game> is the disc image (.iso), the Games on Demand package, or a folder with the game's files (default.xex in it).
The result is a "switch" folder for the root of the SD card. Nothing is sent anywhere: everything happens on this
computer.

What it does: unpacks the game, recompiles its code (Xbox 360 PowerPC) into C++ with rexglue's recompiler,
compiles that for the Switch with Clang, links it with the port's runtime from the kit, gives it the game's own icon
(from its dashboard art), and puts the program next to the game's files. Clang (LLVM) is taken from this computer if it has the right version, or else downloaded once from
the LLVM project into the kit; the recompiler is downloaded once from rexglue's releases.
"""

import argparse
import concurrent.futures
import hashlib
import json
import os
import pathlib
import platform
import shutil
import subprocess
import sys
import tarfile
import time
import urllib.request
import zipfile

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import icon  # noqa: E402
import nro  # noqa: E402

# Default.xex of the copies the port is made for
KNOWN = {
    "3ad6b6af31488336e70a7b2846185c5f49b0ff9e22196363a2bdf3049cdb73a9": "Naughty Bear Gold Edition (Games on Demand)",
}
LLVM_VERSION = "21.1.8"
# The recompiler: rexglue's own release, the one the port is made with. Its code output was checked to be the same
# as our build's, file for file.
REXGLUE_VERSION = "0.15.0"
REXGLUE = {
    ("linux", "x86_64"): ("linux-amd64", "d017bc343f212b590623a155c4aceec1e26a05d34e4f8667ae23f47c40425fc9"),
    ("linux", "arm64"): ("linux-arm64", "99b05d08fcfa12e46c749ac043b09699291c9bce18cd1d60a8c8a75a9c75f5ae"),
    ("macos", "arm64"): ("mac-arm64", "19bb730bb1c5a29f0b58be37d08a9d53b071932e781481bef80ce54f11a05365"),
    ("windows", "x86_64"): ("win-amd64", "4e0677a3057a93f0f83dfd71ca0a084daa671329bef5b97e3e9d013215d277c0"),
}


def say(text):
    print(text, flush=True)


def fail(text):
    print("\nStopped: " + text, file=sys.stderr)
    sys.exit(1)


def find_kit():
    for kit in (HERE / "kit", HERE.parent / "kit", HERE.parents[1] / "work/kit"):
        if (kit / "kit.json").exists():
            return kit
    fail("the kit folder is missing next to build_pack.py")


def system_name():
    machine = platform.machine().lower()
    arch = "arm64" if machine in ("arm64", "aarch64") else "x86_64"
    return {"Linux": "linux", "Darwin": "macos", "Windows": "windows"}.get(platform.system(), "unknown"), arch


def clang_version(clang):
    """The full version, such as 21.1.8, or None."""
    try:
        out = subprocess.run([clang, "-dumpversion"], capture_output=True, text=True, timeout=30).stdout
        return out.strip() or None
    except (OSError, subprocess.SubprocessError):
        return None


def find_clang(kit, wanted, given):
    """Clang LLVM_VERSION exactly, so that everyone's build gives the same program; or the one asked for."""
    exe = ".exe" if platform.system() == "Windows" else ""
    if given:
        version = clang_version(given)
        if not version or version.split(".")[0] != str(wanted):
            fail(f"{given} is not Clang {wanted}")
        if version != LLVM_VERSION:
            say(f"Note: Clang {version} instead of {LLVM_VERSION}: the program may differ a little from other people's.")
    candidates = [given] if given else []
    candidates += [str(kit / "llvm/bin/clang++") + exe, f"clang++-{wanted}", "clang++"]
    for clang in candidates:
        if clang and (clang == given or clang_version(clang) == LLVM_VERSION):
            path = shutil.which(clang) or clang
            lld = pathlib.Path(path).with_name("ld.lld" + exe)
            for name in (str(lld), f"ld.lld-{wanted}", "ld.lld"):
                if shutil.which(name) or pathlib.Path(name).exists():
                    return path, shutil.which(name) or name
    if given:
        fail(f"{given} has no ld.lld next to it")
    return download_llvm(kit, wanted)


def download(url, archive, sha256=None):
    if not archive.exists():
        part = archive.with_suffix(".part")
        try:
            with urllib.request.urlopen(url) as response, open(part, "wb") as f:
                total = int(response.headers.get("Content-Length", 0))
                done = shown = 0
                while chunk := response.read(1 << 20):
                    f.write(chunk)
                    done += len(chunk)
                    if total and done * 100 // total != shown:
                        shown = done * 100 // total
                        print(f"\r  {shown}%", end="", flush=True)
            print()
        except OSError as e:
            fail(f"could not download {url}: {e}")
        part.rename(archive)
    if sha256:
        digest = hashlib.sha256(archive.read_bytes()).hexdigest()
        if digest != sha256:
            archive.unlink()
            fail(f"{archive.name} is not the expected file (sha256 {digest}); try again")


def find_recompiler(kit):
    """rexglue for this computer: from the kit if it has one, else rexglue's release, downloaded once."""
    system, arch = system_name()
    exe = "rexglue.exe" if system == "windows" else "rexglue"
    for tools in (kit / "tools" / f"{system}-{arch}", kit / "rexglue"):
        if (tools / "bin" / exe).exists():
            return tools, tools / "bin" / exe
    if (system, arch) not in REXGLUE:
        fail(f"rexglue has no release for {system} {arch}")
    name, sha256 = REXGLUE[(system, arch)]
    archive = kit / f"rexglue-sdk-{REXGLUE_VERSION}-{name}.zip"
    say(f"Downloading the recompiler (rexglue {REXGLUE_VERSION}), once (about 120 MB)...")
    download(f"https://github.com/rexglue/rexglue-sdk/releases/download/v{REXGLUE_VERSION}/{archive.name}", archive, sha256)
    target = kit / "rexglue"
    shutil.rmtree(target, ignore_errors=True)
    with zipfile.ZipFile(archive) as z:
        for member in z.infolist():
            parts = pathlib.PurePosixPath(member.filename).parts
            if len(parts) < 3 or parts[1] not in ("bin", "lib", "licenses") or member.is_dir():
                continue
            if parts[-1].endswith((".pdb", ".a", ".lib")):
                continue
            out = target.joinpath(*parts[1:])
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_bytes(z.read(member))
            mode = (member.external_attr >> 16) & 0o777
            if mode:
                out.chmod(mode)
    archive.unlink()
    (target / "bin" / exe).chmod(0o755)
    return target, target / "bin" / exe


def download_llvm(kit, wanted):
    system, arch = system_name()
    files = {
        ("linux", "x86_64"): f"LLVM-{LLVM_VERSION}-Linux-X64.tar.xz",
        ("linux", "arm64"): f"LLVM-{LLVM_VERSION}-Linux-ARM64.tar.xz",
        ("macos", "arm64"): f"LLVM-{LLVM_VERSION}-macOS-ARM64.tar.xz",
        ("windows", "x86_64"): f"clang+llvm-{LLVM_VERSION}-x86_64-pc-windows-msvc.tar.xz",
    }
    name = files.get((system, arch))
    if not name:
        fail(f"no LLVM download known for {system} {arch}; install Clang {wanted} and pass --clang")
    url = f"https://github.com/llvm/llvm-project/releases/download/llvmorg-{LLVM_VERSION}/{name}"
    archive = kit / name
    say(f"Downloading Clang {LLVM_VERSION} from the LLVM project, once (about 2 GB)...")
    download(url, archive)
    say("Unpacking Clang...")
    target = kit / "llvm"
    with tarfile.open(archive) as tar:
        top = tar.getmembers()[0].name.split("/")[0]
        tar.extractall(kit, filter="data")
    (kit / top).rename(target)
    archive.unlink()
    exe = ".exe" if system == "windows" else ""
    return str(target / "bin" / ("clang++" + exe)), str(target / "bin" / ("ld.lld" + exe))


def find_xex(folder):
    for f in folder.iterdir():
        if f.name.lower() == "default.xex":
            return f
    return None


def unpack(kit, source, build):
    """The game's files in a folder, unpacked if they are in an image or package."""
    if source.is_dir() and find_xex(source):
        return source
    target = build / "game"
    if target.exists() and find_xex(target):
        return target
    say("Unpacking the game...")
    shutil.rmtree(target, ignore_errors=True)
    run_recompiler(kit, ["vfs", "dump", str(source), str(target)])
    if not find_xex(target):
        fail(f"no default.xex in {source}")
    return target


def run_recompiler(kit, args, cwd=None):
    system, _ = system_name()
    tools, exe = find_recompiler(kit)
    env = dict(os.environ)
    if system == "linux":
        env["LD_LIBRARY_PATH"] = str(tools / "lib") + os.pathsep + env.get("LD_LIBRARY_PATH", "")
    elif system == "macos":
        env["DYLD_LIBRARY_PATH"] = str(tools / "lib")
    result = subprocess.run([str(exe)] + args, cwd=cwd, env=env, capture_output=True, text=True)
    if result.returncode != 0:
        fail("the recompiler failed:\n" + (result.stdout + result.stderr)[-3000:])
    return result


def recompile(kit, game, build):
    project = build / "code"
    xex = find_xex(game)
    generated = project / "generated/default"
    stamp = project / "made-from.txt"
    key = f"{xex.stat().st_size} {xex.stat().st_mtime_ns} {(kit / 'game/naughtybear_manifest.toml').stat().st_mtime_ns}"
    if generated.exists() and stamp.exists() and stamp.read_text() == key:
        return project
    say("Recompiling the game's code (a minute or two)...")
    shutil.rmtree(project, ignore_errors=True)
    shutil.copytree(kit / "game/src", project / "src")
    manifest = (kit / "game/naughtybear_manifest.toml").read_text()
    manifest = manifest.replace('game_root = "../work/game"', f"game_root = {json.dumps(game.as_posix())}")
    manifest = manifest.replace('file_path = "../work/game/Default.xex"', f"file_path = {json.dumps(xex.as_posix())}")
    (project / "naughtybear_manifest.toml").write_text(manifest)
    run_recompiler(kit, ["codegen", "naughtybear_manifest.toml"], cwd=project)
    stamp.write_text(key)
    return project


def compile_all(kit, info, clang, project, build, jobs):
    # -nostdinc++: LLVM's own downloads bring libc++'s headers, which Clang would take before the kit's C++ library
    flags = ["-nostdinc++"] + [f.replace("{kit}", kit.as_posix()).replace("{game}", project.as_posix()) for f in info["flags"]]
    objects = build / "objects"
    objects.mkdir(exist_ok=True)
    generated = project / "generated/default"
    pch = objects / "naughtybear_pch.pch"
    pch_header = generated / "naughtybear_pch.h"
    if not pch.exists() or pch.stat().st_mtime < pch_header.stat().st_mtime:
        subprocess.run([clang] + flags + ["-x", "c++-header", str(pch_header), "-o", str(pch)], check=True)
    sources = sorted(p for p in generated.glob("*.cpp") if "naughtybear_register" not in p.name)
    sources += [kit / "game/register.cpp", kit / "game/hooks.cpp"]

    def one(source):
        out = objects / (source.stem + ".o")
        if out.exists() and out.stat().st_mtime > max(source.stat().st_mtime, pch.stat().st_mtime):
            return out, None
        cmd = [clang] + flags + ["-include-pch", str(pch), "-c", str(source), "-o", str(out)]
        result = subprocess.run(cmd, capture_output=True, text=True)
        return out, (result.stderr if result.returncode else None)

    say(f"Compiling for the Switch: {len(sources)} files, {jobs} at a time (this takes a while)...")
    start, done, outs = time.time(), 0, []
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        for out, error in pool.map(one, sources):
            if error:
                fail(f"compiling {out.stem} failed:\n{error[-3000:]}")
            done += 1
            outs.append(out)
            print(f"\r  {done}/{len(sources)}, {time.time() - start:.0f} s", end="", flush=True)
    print()
    return outs


def link(kit, info, lld, objects, build):
    say("Linking...")
    lib = kit / "lib"
    elf = build / "naughty-bear.elf"
    cmd = [lld, "-EL", "-m", "aarch64elf", "-T", str(kit / "switch.ld"), "-pie", "--no-dynamic-linker", "--gc-sections",
           "-z", "text", "-z", "now", "-z", "nodynamic-undefined-weak", "-z", "pack-relative-relocs",
           "--build-id=sha1", "-o", str(elf)]
    cmd += [str(lib / f) for f in info["start"]] + ["--undefined=main"]
    cmd += [f"--wrap={name}" for name in info["wrap"]]
    cmd += [str(o) for o in objects]
    cmd += ["--whole-archive"] + [str(lib / f) for f in info["whole"]] + ["--no-whole-archive"]
    cmd += ["--start-group"] + [str(lib / f) for f in info["rest"]] + ["--end-group"]
    cmd += [f if f.startswith("--") else str(lib / f) for f in info["end"]]
    # Through a response file: on Windows the whole command would be longer than a command line may be
    quote = lambda a: '"' + a.replace("\\", "/").replace('"', '\\"') + '"'
    rsp = build / "link.rsp"
    rsp.write_text("\n".join(quote(a) for a in cmd[1:]) + "\n")
    result = subprocess.run([lld, "--rsp-quoting=posix", f"@{rsp}"], capture_output=True, text=True)
    if result.returncode:
        fail("linking failed:\n" + result.stderr[-3000:])
    return elf


def main():
    parser = argparse.ArgumentParser(description="Builds Naughty Bear for the Switch from your own copy.")
    parser.add_argument("game", type=pathlib.Path, help="disc image, Games on Demand package or game folder")
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path.cwd(), help="where the switch folder goes")
    parser.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 1), help="files compiled at a time")
    parser.add_argument("--clang", help="clang++ to use (the version the kit was made with)")
    parser.add_argument("--keep", action="store_true", help="keep the build folder (makes the next build faster)")
    parser.add_argument("--any-copy", action="store_true", help="build even from a copy the port is not made for")
    args = parser.parse_args()

    kit = find_kit()
    info = json.loads((kit / "kit.json").read_text())
    source = args.game.resolve()
    if not source.exists():
        fail(f"{source} does not exist")
    build = args.out.resolve() / "naughty-bear-build"
    build.mkdir(parents=True, exist_ok=True)

    game = unpack(kit, source, build)
    xex = find_xex(game)
    digest = hashlib.sha256(xex.read_bytes()).hexdigest()
    if digest in KNOWN:
        say(f"Found {KNOWN[digest]}.")
    else:
        message = (f"this copy's default.xex (sha256 {digest}) is not one the port is made for. The port's changes to the "
                   "game point at places in one exact version of it; with another version they would point at the wrong "
                   "places, and the game would crash or misbehave. Supported: " + ", ".join(KNOWN.values()) +
                   " (see the README).")
        if not args.any_copy:
            fail(message + " To try anyway, add --any-copy.")
        say("Warning: " + message + " Trying anyway, as asked.")

    clang, lld = find_clang(kit, info["clang"], args.clang)
    project = recompile(kit, game, build)
    objects = compile_all(kit, info, clang, project, build, args.jobs)
    elf = link(kit, info, lld, objects, build)

    folder = args.out.resolve() / "switch/naughty-bear"
    folder.mkdir(parents=True, exist_ok=True)
    nacp = nro.make_nacp(info["name"], info["author"], info["port_version"])
    picture = b""
    nxeart = next((f for f in game.iterdir() if f.name.lower() == "nxeart"), None)
    if nxeart:
        try:
            picture = icon.icon_from_nxeart(nxeart.read_bytes()) or b""
        except (ValueError, IndexError, KeyError) as e:
            say(f"Could not make the icon from the game's art ({e}); the Homebrew Menu shows its standard one.")
    (folder / "naughty-bear.nro").write_bytes(nro.elf_to_nro(elf.read_bytes(), nacp, picture))
    if game.resolve() != (folder / "game").resolve():
        say("Copying the game's files...")
        # $SystemUpdate is an Xbox system update: the port has no use for it
        shutil.copytree(game, folder / "game", dirs_exist_ok=True, ignore=shutil.ignore_patterns("$SystemUpdate"))
    if not args.keep:
        shutil.rmtree(build, ignore_errors=True)
    digest = hashlib.sha256((folder / "naughty-bear.nro").read_bytes()).hexdigest()
    say(f"\nnaughty-bear.nro: sha256 {digest}")
    say("(Handy for bug reports: the same copy of the game and the same release should give the same file.)")
    say(f"\nDone. Copy the \"switch\" folder in {args.out.resolve()} to the root of your SD card.")


if __name__ == "__main__":
    main()
