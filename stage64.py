"""Place a private 64-bit DAO build next to bin_ship. No downloads or registry changes.

Python 3.10 or newer. The packaged version finds the six compiled files under
payload/. A developer build can instead supply --engine, --providers and --media.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ENTRY = "DAOrigins64.exe"
MEDIA64 = ("dao-media64.dll", "dao-visibility64.dll")
MEDIA32 = ("dao-media-x86.exe", "dao-visibility-x86.exe")
TREE = "dao-speedtree-x86.exe"
X86, AMD64 = 0x14C, 0x8664
D3D = "d3dx9_36.dll"
LAUNCH = r"""@echo off
setlocal EnableExtensions DisableDelayedExpansion
pushd "%~dp0" || exit /b 2
if not exist "..\packages\core\" goto :folder
if not exist "..\modules\single player\singleplayer.cif" goto :folder
if not exist "UserData\" mkdir "UserData"
if not exist "UserData\" goto :folder
".\DAOrigins64.exe" -writedir=.\UserData
set "Result=%errorlevel%"
if not "%Result%"=="0" (
    echo The game exited with code %Result%.
    echo See UserData\BioWare\Dragon Age\Logs and check the VC++ 2005 SP1 x86 runtime.
    pause
)
popd
exit /b %Result%
:folder
echo Put the writable port folder next to bin_ship, modules and packages.
pause
popd
exit /b 2
"""


def sha(path):
    digest = hashlib.sha256()
    with path.open("rb") as src:
        for block in iter(lambda: src.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def require(value, reason):
    if not value:
        raise ValueError(reason)


def find_file(base, filename):
    p = base / filename
    if p.is_file():
        return p
    if base.is_dir():
        for candidate in base.iterdir():
            if candidate.name.casefold() == filename.casefold() and candidate.is_file():
                return candidate
    raise ValueError(f"Missing {p}")


STARTUP_MOVIES = (
    "dragon_age_ea_logo.bik", "dragon_age_main.bik",
    "game_intro_head.bik", "game_intro_head2.bik", "game_introduction.bik",
)


def check_movies(game):
    """Report absent or incomplete opening movies without blocking existing saves."""
    directory = game / "packages/core/data/movies"
    problems = {}
    for name in STARTUP_MOVIES:
        try:
            path = find_file(directory, name)
            with path.open("rb") as src:
                header = src.read(12)
            # PC Bink stores the complete length minus eight, then frame count.
            if len(header) != 12 or not header.startswith(b"BIK"):
                problems[name] = "missing Bink header"
            else:
                size, frames = struct.unpack_from("<II", header, 4)
                if not frames or size + 8 > path.stat().st_size:
                    problems[name] = "incomplete Bink file"
        except ValueError:
            problems[name] = "missing"
        except OSError:
            problems[name] = "unreadable"
    return problems


def texture_packs(game):
    """Match the engine's archive discovery without opening large packs."""
    available = set()
    for level in ("medium", "high"):
        folder = game / "packages/core/textures" / level
        try:
            for item in folder.iterdir():
                if item.suffix.casefold() == ".erf" and item.is_file() and item.stat().st_size >= 32:
                    available.add(level)
                    break
        except OSError:
            continue
    return available


def check_pe(p, expected):
    with p.open("rb") as src:
        dos = src.read(64)
        require(len(dos) == 64 and dos[:2] == b"MZ", f"Invalid Windows image {p}")
        src.seek(struct.unpack_from("<I", dos, 60)[0])
        nt = src.read(26)
        require(len(nt) == 26 and nt[:4] == b"PE\0\0", f"Missing PE header in {p}")
        actual, = struct.unpack_from("<H", nt, 4)
        fmt, = struct.unpack_from("<H", nt, 24)
    target = "x64" if expected == AMD64 else "x86"
    require(actual == expected and fmt == (0x20B if expected == AMD64 else 0x10B),
            f"{p} must be {target}. Found machine 0x{actual:04x}.")


def dependencies():
    filename = HERE / "dependencies.json"
    if not filename.is_file():
        filename = HERE / "evidence/linked/dependencies.json"
    return json.loads(filename.read_text(encoding="utf8"))


def deployment_sources(args):
    roots = [args.engine, args.providers, args.media]
    if any(roots):
        require(all(roots), "Pass --engine, --providers and --media together")
        yield args.engine / "out", ENTRY, AMD64, None
        yield args.providers / "x86", TREE, X86, None
        for filename in MEDIA64:
            yield args.media / "x64", filename, AMD64, None
        for filename in MEDIA32:
            yield args.media / "x86", filename, X86, None
    else:
        folder = HERE / "payload"
        hashes = json.loads((HERE / "payload.json").read_text(encoding="utf8"))
        for filename in (ENTRY, *MEDIA64, TREE, *MEDIA32):
            yield folder, filename, AMD64 if filename in (ENTRY, *MEDIA64) else X86, hashes[filename]
    reference = dependencies()
    for name, digest in reference["x86"].items():
        yield args.game / "bin_ship", name, X86, digest
    # A Box3D build links its physics in and loads no PhysX libraries.
    marker = args.engine / "out/physics.txt" if args.engine else None
    box = bool(marker and marker.is_file() and marker.read_text().strip() == "box3d")
    require(box or args.physx284, "Pass --physx284 with the PhysX 2.8.4.6 SDK")
    physx = args.physx284
    if not box and (physx / "Bin/win64").is_dir():
        physx = physx / "Bin/win64"
    for name, digest in reference["x64"].items():
        if name != D3D and not box:
            yield physx, name, AMD64, digest
    if args.d3dx9:
        dx = args.d3dx9
    elif os.name == "nt":
        sub = "System32" if sys.maxsize > 2**32 else "Sysnative"
        dx = Path(os.environ["SystemRoot"]) / sub / D3D
    else:
        raise ValueError("Provide --d3dx9 with the x64 d3dx9_36.dll from DirectX")
    require(dx.name.lower() == D3D, f"Expected {D3D}")
    yield dx.parent, D3D, AMD64, reference["x64"][D3D]


def stage(args):
    game = args.game.resolve(strict=True)
    name = args.folder
    require(name.isascii() and name.replace("-", "").replace("_", "").isalnum()
            and 1 <= len(name) <= 48 and name.lower() not in {"bin_ship", "modules", "data", "packages"},
            "Choose a new folder name using letters, numbers, - and _")
    reserved = {"con", "prn", "aux", "nul"}
    reserved.update(prefix + str(n) for prefix in ("lpt", "com") for n in range(1, 10))
    require(name.casefold() not in reserved, "Choose a folder name that is available on Windows")
    target = game / name
    require(not target.exists() and not target.is_symlink(), f"{target} exists. Use another --folder.")
    find_file(game / "bin_ship", "DAOrigins.exe")
    find_file(game / "modules/single player", "singleplayer.cif")
    for stem in ("2da", "anims", "face", "gui", "modelhierarchies", "modelmeshdata",
                 "materials", "shaders", "scripts", "textures"):
        find_file(game / "packages/core/data", stem + ".erf")
    find_file(game / "packages/core/audio/sound", "audio_categories.fev")
    problems = check_movies(game)
    for movie, problem in problems.items():
        print(f"Warning - {movie} is {problem} in packages/core/data/movies.", file=sys.stderr)
    if problems:
        print("An intro may show a black screen. Restore the original movies or press Escape to skip.",
              file=sys.stderr)
    packs = texture_packs(game)
    if packs == {"medium"}:
        print("Only the Medium texture pack was found. Automatic setup will avoid High. "
              "For existing profiles with white armor, select Medium under Options > Video > Texture Detail "
              "and restart the game.", file=sys.stderr)
    elif not packs:
        print("Warning - no base texture archives found in packages/core/textures/medium or high. "
              "Restore the original packs if textures are missing.", file=sys.stderr)
    elif "medium" not in packs:
        print("Only the High texture pack was found. Low and Medium require the Medium pack.", file=sys.stderr)
    inputs = {}
    for base, filename, arch, expected in deployment_sources(args):
        require(filename == Path(filename).name and filename.lower().endswith((".dll", ".exe")),
                "Invalid deployment filename")
        source = find_file(base, filename)
        check_pe(source, arch)
        digest = sha(source)
        require(not expected or digest == expected, f"Wrong file version or checksum for {source}")
        inputs[filename] = source, digest
    print(f"Verified {len(inputs)} Windows images, including all three Win32 workers.")
    if args.check_only:
        print("No changes made.")
        return
    with tempfile.TemporaryDirectory(prefix="dao64-stage-", dir=game) as temp:
        root = Path(temp) / name
        root.mkdir()
        for filename, (source, digest) in inputs.items():
            shutil.copyfile(source, root / filename)
            require(sha(root / filename) == digest, f"Copy error for {filename}")
        (root / "Play64.cmd").write_bytes(LAUNCH.replace("\n", "\r\n").encode("ascii"))
        (root / "UserData").mkdir()
        summary = "".join(f"{digest}  {filename}\n" for filename, (_, digest) in sorted(inputs.items()))
        (root / "SHA256SUMS").write_text(summary, encoding="ascii")
        require(not target.exists() and not target.is_symlink(), "Target appeared during staging.")
        root.rename(target)
    print(f"Start {target / 'Play64.cmd'}")
    print("Keep the original bin_ship intact. Use copies of saves for testing.")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--game", required=True, type=Path, help="Parent of bin_ship and packages")
    p.add_argument("--physx284", type=Path, help="PhysX 2.8.4.6 SDK root or its Bin/win64. Not used by a Box3D build")
    p.add_argument("--d3dx9", type=Path, help="x64 d3dx9_36.dll, defaults to the system copy on Windows")
    p.add_argument("--folder", default="DAOPhase5", help="New child of --game. Never overwrite a run.")
    p.add_argument("--check-only", action="store_true")
    for name in ("engine", "providers", "media"):
        p.add_argument("--" + name, type=Path, help="Developer build output")
    stage(p.parse_args())


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, KeyError) as e:
        sys.exit(str(e))
