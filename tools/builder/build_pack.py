"""Builds Naughty Bear for the Switch from your own copy of the game.

    python3 build_pack.py <game> [--out <folder>] [--jobs <n>] [--clang <clang++>] [--keep]

<game> is a folder with the game's files (default.xex in it).
The result is a "switch" folder for the root of the SD card. Nothing is sent anywhere: everything happens on this
computer.

What it does: unpacks the game, recompiles its code (Xbox 360 PowerPC) into C++ with the base's recompiler and its
tools, compiles that for the Switch with Clang, links it with the port from the kit, gives it the game's own icon (from
its dashboard art), and puts the program next to the game's files. Clang (LLVM) is downloaded once from the LLVM project
into the kit: that exact version, so that everyone's build gives the same program.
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


def find_clang(kit, given):
    """LLVM's own Clang LLVM_VERSION, or the one asked for. A system's own Clang may be changed, so it isn't looked for."""
    exe = ".exe" if platform.system() == "Windows" else ""
    clang = pathlib.Path(shutil.which(given) or given) if given else kit / "llvm/bin" / ("clang++" + exe)
    version = clang_version(str(clang))
    if given and not version:
        fail(f"{given} is not a Clang")
    if version == LLVM_VERSION or given:
        if version != LLVM_VERSION or given:
            say(f"Note: Clang {version} from {clang}: the program may differ from other people's.")
        for lld in (clang.resolve().with_name("ld.lld" + exe), clang.with_name("ld.lld" + exe)):
            if lld.exists():
                return str(clang), str(lld)
        fail(f"{clang} has no ld.lld next to it")
    return download_llvm(kit)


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
    system, arch = system_name()
    tools = kit / "tools" / f"{system}-{arch}"
    exe = tools / ("rexglue.exe" if system == "windows" else "rexglue")
    if not exe.exists():
        fail(f"the kit has no recompiler for {system} {arch} yet")
    return tools, exe


def download_llvm(kit):
    system, arch = system_name()
    files = {
        ("linux", "x86_64"): f"LLVM-{LLVM_VERSION}-Linux-X64.tar.xz",
        ("linux", "arm64"): f"LLVM-{LLVM_VERSION}-Linux-ARM64.tar.xz",
        ("macos", "arm64"): f"LLVM-{LLVM_VERSION}-macOS-ARM64.tar.xz",
        ("windows", "x86_64"): f"clang+llvm-{LLVM_VERSION}-x86_64-pc-windows-msvc.tar.xz",
    }
    name = files.get((system, arch))
    if not name:
        fail(f"no LLVM download known for {system} {arch}; install Clang {LLVM_VERSION} and pass --clang")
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


def run_recompiler(kit, args, cwd, image):
    system, _ = system_name()
    tools, exe = find_recompiler(kit)
    env = dict(os.environ, REXGLUE_DUMP_IMAGE=str(image))
    if system == "linux":
        env["LD_LIBRARY_PATH"] = str(tools) + os.pathsep + env.get("LD_LIBRARY_PATH", "")
    elif system == "macos":
        env["DYLD_LIBRARY_PATH"] = str(tools)
    result = subprocess.run([str(exe)] + args, cwd=cwd, env=env, capture_output=True, text=True)
    if result.returncode != 0:
        fail("the recompiler failed:\n" + (result.stdout + result.stderr)[-3000:])


def recompile(kit, xex, build):
    """The game's code as C++, in a folder of the kit's sources: always the whole way from a clean folder, because the
    tools' result depends on what they find there."""
    project, digest = build / "source", hashlib.sha256()
    for f in sorted((kit / "source").rglob("*")):
        if f.is_file():
            digest.update(f.relative_to(kit).as_posix().encode() + b"\0" + f.read_bytes())
    digest.update(xex.read_bytes())
    stamp = build / "source-made-from.txt"
    if stamp.exists() and stamp.read_text() == digest.hexdigest():
        return project
    stamp.unlink(missing_ok=True)
    shutil.rmtree(project, ignore_errors=True)
    shutil.copytree(kit / "source", project)
    (project / "out").mkdir()
    (project / "app/assets").mkdir()
    shutil.copyfile(xex, project / "app/assets/default.xex")
    say("Recompiling the game's code...")
    run_recompiler(kit, ["codegen", "--ignore-stamp", "renut_manifest.toml"], project / "app", project / "out/renut_image.bin")
    say("Optimising it (about 15 to 30 minutes)...")
    env = {k: v for k, v in os.environ.items() if not k.startswith(("RENUT_", "BANJO_", "SASRT_", "REX"))}
    env.update(PYTHONHASHSEED="0", PYTHONDONTWRITEBYTECODE="1")
    steps, tail = 0, []
    with subprocess.Popen([sys.executable, "tools/post_codegen.py"], cwd=project, env=env, text=True, encoding="utf-8",
                          errors="replace", stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as process:
        for line in process.stdout:
            tail = tail[-40:] + [line]
            if line.startswith("post_codegen: step #"):
                steps += 1
                print(f"\r  step {steps}", end="", flush=True)
    print()
    if process.returncode:
        fail("optimising the code failed:\n" + "".join(tail))
    # One function with 71,038 calls, which Clang compiles for over ten minutes; the table in renut_init.cpp has the same
    (project / "app/generated/renut_register.cpp").write_text("""#include "renut_init.h"
#include <rex/system/function_dispatcher.h>
void renut_RegisterFunctions(rex::runtime::IModuleRegistrar* registrar) {
  for (const PPCFuncMapping* f = PPCFuncMappings; f->host; ++f) registrar->SetFunction(uint32_t(f->guest), f->host);
}
""", newline="\n")
    stamp.write_text(digest.hexdigest())
    return project


def sources_of(project):
    generated = project / "app/generated"
    number = lambda p: int(p.name.split(".")[1])
    code = [generated / "renut_init.cpp", generated / "renut_register.cpp"]
    code += sorted(generated.glob("renut_recomp.*.cpp"), key=number)
    cpu = project / "app/src/cpu"
    hot = [cpu / "banjo_hot_guest.cpp"] + sorted(cpu.glob("banjo_hot_shard_*.cpp"), key=lambda p: int(p.stem.split("_")[-1]))
    return [("code", p) for p in code] + [("hot", p) for p in hot]


def compile_all(kit, info, clang, project, build, jobs):
    objects = build / "objects"
    objects.mkdir(exist_ok=True)
    newest = (build / "source-made-from.txt").stat().st_mtime
    # Paths in the program: from the project's or the kit's folder on, never this computer's own folders
    names = [f"-ffile-prefix-map={project.as_posix()}/=", f"-ffile-prefix-map={kit.as_posix()}/include/sdk/=sdk/",
             f"-ffile-prefix-map={kit.as_posix()}/include/=", "-no-canonical-prefixes"]
    flags = {kind: [f.replace("{kit}", kit.as_posix()).replace("{game}", project.as_posix()) for f in fs] + names
             for kind, fs in info["flags"].items()}
    sources = sources_of(project)

    def one(item):
        kind, source = item
        out = objects / (source.stem + ".o")
        if out.exists() and out.stat().st_mtime > newest:
            return out, None
        part = out.with_suffix(".part")
        result = subprocess.run([clang] + flags[kind] + ["-c", str(source), "-o", str(part)], capture_output=True, text=True)
        if result.returncode == 0:
            part.replace(out)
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
    elf = build / "naughty-bear.elf"
    args = ["-T", str(kit / "switch.ld"), "-o", str(elf)]
    for a in info["link"]:
        args += [str(o) for o in objects] if a == "{game}" else [a.replace("{lib}", (kit / "lib").as_posix())]
    # Through a response file: on Windows the whole command would be longer than a command line may be
    quote = lambda a: '"' + a.replace("\\", "/").replace('"', '\\"') + '"'
    rsp = build / "link.rsp"
    rsp.write_text("\n".join(quote(a) for a in args) + "\n", encoding="utf-8")
    result = subprocess.run([lld, "--rsp-quoting=posix", f"@{rsp}"], capture_output=True, text=True)
    if result.returncode:
        fail("linking failed:\n" + result.stderr[-3000:])
    return elf


def find_node():
    node = shutil.which("node")
    if node:
        out = subprocess.run([node, "--version"], capture_output=True, text=True).stdout.strip()
        if out.startswith("v") and int(out[1:].split(".")[0]) >= 20:
            return node
    fail("Node.js 20 or newer is needed for the shaders: https://nodejs.org")


def make_shaders(kit, node, project, game, folder, jobs):
    say("Translating the game's shaders (a few minutes)...")
    shaders = kit / "shaders"
    result = subprocess.run([node, "--no-warnings", str(shaders / "shaders.mjs"), str(shaders / "tools"), str(shaders / "lib"),
                             str(project / "out/renut_image.bin"), str(game), str(folder / "deko3d_glsl.bin"),
                             str(max(1, min(jobs, 8)))])
    if result.returncode:
        fail("the shaders could not be translated")


def main():
    parser = argparse.ArgumentParser(description="Builds Naughty Bear for the Switch from your own copy.")
    parser.add_argument("game", type=pathlib.Path, help="the folder with the game's files (default.xex in it)")
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path.cwd(), help="where the switch folder goes")
    parser.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 1), help="files compiled at a time")
    parser.add_argument("--clang", help="another clang++ to use, for testing")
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

    game = source
    xex = find_xex(game) if game.is_dir() else None
    if not xex:
        fail(f"no default.xex in {source}: pass the folder your copy was extracted to")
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

    node = find_node()
    clang, lld = find_clang(kit, args.clang)
    project = recompile(kit, xex, build)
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
    make_shaders(kit, node, project, game, folder, args.jobs)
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
