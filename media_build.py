"""Build and compare the two media/visibility adapters with the original Win32 DLLs.

Use the matching VS 2022 prompt for each "build" command. Run "test" with both
architectures available. Generated declarations and local DLLs stay in the
private build and test directories.
"""
import argparse
import csv
import difflib
import json
import os
from collections import defaultdict
from pathlib import Path
import shutil
import subprocess
import sys

from backends import fmod_plan
from providers import ROOT, Tools, check_output, file, new_dir, path, require, run, sha, win

API = ROOT / "evidence/amd64-api.csv"
CODE = ROOT / "backends"
HEADER = ROOT / "source/include"
FAMILIES = {"Bink": 15, "Umbra": 44, "FMOD": 67}
LIBRARIES = {"media": ("Bink", "FMOD"), "visibility": ("Umbra",)}
FILES = ("fmodex.dll", "fmod_event.dll", "binkw32.dll", "umbra.dll")
MOVIES = (
    "modules/single player/data/movies/bhmcs_intro.bik",
    "modules/single player/data/movies/dalish_elf_intro.bik",
    "modules/single player/data/movies/hn_intro_pt01.bik",
    "packages/core/data/movies/dragon_age_ea_logo.bik",
    "packages/core/data/movies/dragon_age_main.bik",
    "packages/core/data/movies/game_intro_head.bik",
    "packages/core/data/movies/game_intro_head2.bik",
)


def abi():
    with API.open(encoding="utf-8-sig", newline="") as f:
        rows = [r for r in csv.DictReader(f) if r["family"] in FAMILIES]
    for family, count in FAMILIES.items():
        sub = [r for r in rows if r["family"] == family]
        require(len(sub) == len({r["amd64_symbol"] for r in sub}) == count,
                "Check the import table for " + family)
    return rows


def original_libraries(tools, rows):
    # LIB /DEF strips stdcall underscores. Use the existing COFF writer for
    # those symbols and let MSVC provide the import descriptors and C++ names.
    sys.path.insert(0, str(ROOT / "source/tools/link"))
    import linklib
    names = defaultdict(list)
    for r in rows:
        names[r["original_dll"].lower()].append(r["x86_import"])
    require(set(names) == set(FILES), "Unexpected Win32 import group")
    for dll, symbols in names.items():
        stem = Path(dll).stem
        split = [s for s in symbols if linklib.is_c_stdcall(s)]
        plain = [s for s in symbols if s not in split]
        dummy = "dao_unused_" + stem
        definition = tools.out / (stem + ".def")
        definition.write_text(f'LIBRARY "{dll}"\nEXPORTS\n' + "\n".join(plain or [dummy]) + "\n",
                              encoding="ascii")
        original = tools.library(stem + ".def", "/def:" + definition.name)
        members = [m for m in linklib.read_archive(original) if not any(dummy in s for s in m[2])]
        members.extend((dll, linklib.short_import_object(s, dll), ["__imp_" + s, s]) for s in split)
        linklib.write_archive(tools.out / (stem + ".lib"), members)


def headers(sdk, out):
    source = (HEADER / "GraphicsStructures/ObjectNode.h").read_text(encoding="utf8")
    begin = source.index("namespace Umbra\n{")
    end = source.index("} // namespace Umbra", begin) + len("} // namespace Umbra")
    declaration = source[begin:end]
    require("class Object : public ReferenceCount" in declaration, "Expected Umbra Object")
    (out / "object.inl").write_text(declaration + "\n", encoding="utf8")
    bink = (HEADER / "BINK.h").read_text(encoding="utf8")
    require(bink.count("__declspec(dllimport) ") == FAMILIES["Bink"], "Unexpected Bink header")
    (out / "bink_export.h").write_text(bink.replace("__declspec(dllimport) ", ""), encoding="utf8")
    return fmod_plan.generate(sdk / "fmod", API, out)


def adapter(tools, name, sources, rows):
    exports = [r["amd64_symbol"] for r in rows if r["family"] in LIBRARIES[name]]
    dll = f"dao-{name}64.dll"
    definition = tools.out / (name + ".def")
    definition.write_text(f'LIBRARY "{dll}"\nEXPORTS\n' + "\n".join(exports) + "\n", encoding="ascii")
    run(tools.out, tools.cl, *tools.common, "/LD", *[file(CODE / s) for s in sources],
        "/link", tools.machine, "/OUT:" + dll, "/DEF:" + definition.name,
        "/IMPLIB:" + name + ".lib", log="build-" + dll + ".log")
    file(tools.out / dll)
    return file(tools.out / (name + ".lib"))


def build(args):
    check_output(args.out, args.sdk)
    out = args.out / args.arch
    new_dir(out)
    tools = Tools(args, out)
    tools.common += ["/W4", "/DWIN32", "/D_SILENCE_STDEXT_HASH_DEPRECATION_WARNINGS",
                     "/I" + win(CODE), "/I" + win(args.sdk / "fmod")]
    # Legacy rpcsal.h must not replace the Windows SDK copy.
    os.environ["INCLUDE"] += ";" + win(args.sdk / "dx")
    rows = abi()
    virtuals = headers(args.sdk, out)
    if args.arch == "x86":
        original_libraries(tools, rows)
        video = [out / "binkw32.lib"]
        audio = [*video, out / "fmodex.lib", out / "fmod_event.lib"]
        visibility = [out / "umbra.lib"]
        tools.exe("dao-media-x86", [CODE / "media32.cpp", CODE / "audio32.cpp"], audio)
        tools.exe("dao-visibility-x86", [CODE / "visibility32.cpp"], visibility)
    else:
        video = audio = [adapter(tools, "media", ["video64.cpp", "audio64.cpp"], rows)]
        visibility = [adapter(tools, "visibility", ["visibility64.cpp"], rows)]
    for kind, deps in (("video", video), ("audio", audio), ("visibility", visibility)):
        tools.exe("test-" + kind, [CODE / ("test_" + kind + ".cpp")], deps)
    print(args.arch, "built", len(rows), "linked names and", virtuals, "FMOD virtual methods")


def compare(out, name):
    a, b = [out / arch / (name + ".csv") for arch in ("x86", "x64")]
    raw = a.read_bytes()
    if raw != b.read_bytes():
        diff = difflib.unified_diff(raw.decode("latin1").splitlines(),
                                    b.read_bytes().decode("latin1").splitlines(), n=1)
        raise ValueError(name + " mismatch\n" + "\n".join(list(diff)[:18]))
    rows = raw.decode("latin1").splitlines()
    require(len(rows) > 1, f"Empty {name} measurement")
    return {"rows": len(rows) - 1, "x86_sha256": sha(a), "x64_sha256": sha(b),
            "identical": True}, list(csv.DictReader(rows))


def test(args):
    require(1 <= args.video_cycles <= 1000, "Use 1 to 1000 video cycles")
    check_output(args.out, args.game, args.tools)
    new_dir(args.out)
    movie_paths = [win(file(args.game / name)) for name in MOVIES]
    sound = args.game / "packages/core/audio/sound"
    for stem in ("audio_categories.fev", "glo_gui.fev", "gui.fsb", "party_picker_bank06.fsb"):
        file(sound / stem)
    audio_args = [sound, "audio.csv", "movies.txt"]
    if args.speech:
        voice = args.game / "modules/single player/audio/vo/en-us/vo"
        for stem in ("bed100cr_tamlen.fev", "bed100cr_tamlen.fsb"):
            file(voice / stem)
        audio_args.append(voice)
    reference = ROOT / "evidence/linked/dependencies.json"
    expected = json.loads(file(reference).read_text(encoding="utf8"))["x86"]
    for name in FILES:
        require(sha(args.game / "bin_ship" / name) == expected[name],
                f"Unverified version of {name}. Check the supported game build.")
    for arch in ("x86", "x64"):
        cwd = args.out / arch
        new_dir(cwd)
        for name in FILES:
            shutil.copyfile(args.game / "bin_ship" / name, cwd / name)
        for kind in LIBRARIES:
            if arch == "x64":
                for folder, filename in (("x64", f"dao-{kind}64.dll"), ("x86", f"dao-{kind}-x86.exe")):
                    shutil.copyfile(file(args.tools / folder / filename), cwd / filename)
        (cwd / "movies.txt").write_bytes(("\r\n".join(movie_paths) + "\r\n").encode(
            "mbcs" if os.name == "nt" else "utf8"))
        for kind, argv in (("visibility", ["visibility.csv"]),
                           ("video", ["movies.txt", "video.csv"]),
                           ("audio", audio_args)):
            exe = cwd / ("test-" + kind + ".exe")
            shutil.copyfile(file(args.tools / arch / exe.name), exe)
            run(cwd, exe, *argv, log=kind + ".log", timeout=240)
        if args.video_cycles > 1:
            (cwd / "cycle.txt").write_bytes((cwd / "movies.txt").read_bytes() * args.video_cycles)
            run(cwd, cwd / "test-video.exe", "cycle.txt", "stress.csv",
                log="stress.log", timeout=240 + 15 * args.video_cycles)
    visibility, scene = compare(args.out, "visibility")
    visibility.update({k: sum(int(r[k]) for r in scene)
                       for k in ("instances", "queries", "results", "draws", "vertices", "triangles")})
    require(visibility["queries"] == visibility["draws"] and visibility["results"] > 0,
            "No occlusion query results")
    video, frames = compare(args.out, "video")
    video["movies"] = len({r["movie"] for r in frames})
    require(video["movies"] == len(MOVIES) and len(frames) == 12 * len(MOVIES), "Movie coverage")
    audio, events = compare(args.out, "audio")
    kinds = ["event", "category", "bank", "played", "movie"]
    if args.speech:
        kinds.extend(("speech", "selection", "parameter", "property", "distance"))
    for item in kinds:
        audio[item] = sum(r["kind"] == item for r in events)
        require(audio[item] > 0, "Audio test did not report " + item)
    report = {"Bink": video, "FMOD": audio, "Umbra": visibility}
    if args.video_cycles > 1:
        stress, rows = compare(args.out, "stress")
        stress["cycles"] = args.video_cycles
        stress["opens"] = len({row["movie"] for row in rows})
        require(stress["opens"] == len(MOVIES) * args.video_cycles
                and len(rows) == 12 * stress["opens"], "Incomplete repeated video test")
        for index, row in enumerate(rows):
            ref = frames[index % len(frames)]
            require(all(row[k] == v for k, v in ref.items() if k != "movie"),
                    f"Repeated playback changed at sample {index}")
        report["BinkStress"] = stress
    text = json.dumps(report, indent=2)
    (args.out / "comparison.json").write_text(text + "\n", encoding="utf8")
    print(text)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    sub = p.add_subparsers(dest="action", required=True)
    make = sub.add_parser("build")
    make.add_argument("--arch", required=True, choices=["x86", "x64"])
    make.add_argument("--compiler", type=path)
    make.add_argument("--sdk", required=True, type=path)
    check = sub.add_parser("test")
    check.add_argument("--game", required=True, type=path)
    check.add_argument("--tools", required=True, type=path)
    check.add_argument("--speech", action="store_true",
                       help="Check the English 3D speech bank and sound selection callback")
    check.add_argument("--video-cycles", type=int, default=1,
                       help="Set to 30 to also compare 210 movie opens and 2,520 frames")
    for verb in (make, check):
        verb.add_argument("--out", type=path, required=True)
    args = p.parse_args()
    (build if args.action == "build" else test)(args)


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, ValueError, subprocess.TimeoutExpired) as exc:
        sys.exit(str(exc))
