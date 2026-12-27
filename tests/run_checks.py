"""Compile and run the standalone tests with the active Visual Studio target."""

import argparse
import os
from pathlib import Path
import shutil
import struct
import subprocess

from property_unit import prepare

HERE = Path(__file__).resolve().parent
KIT = HERE.parent


def winpath(path):
    return ("" if os.name == "nt" else "Z:") + path.resolve().as_posix()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--arch", choices=["x86", "x64"], required=True)
    p.add_argument("--compiler", type=Path, help="VS 2022 target compiler directory")
    p.add_argument(
        "--sdk", type=Path, help="Enables the engine and vendor layout report"
    )
    p.add_argument(
        "--build64", type=Path, help="Use the staged PhysX headers in this x64 build"
    )
    p.add_argument(
        "--dx-lib", type=Path, help="AMD64 DirectX SDK d3dx9.lib for the graphics test"
    )
    p.add_argument("--dx-runtime", type=Path, help="Locally installed x64 d3dx9_36.dll")
    p.add_argument(
        "--save", type=Path, action="append", default=[],
        help="Read-only PC save to check. Repeat for additional files."
    )
    args = p.parse_args()
    exe = args.compiler / "cl.exe" if args.compiler else shutil.which("cl.exe")
    if not exe or not Path(exe).exists():
        p.error("Use a VS 2022 Native Tools prompt or pass --compiler")
    if not os.environ.get("INCLUDE") or not os.environ.get("LIB"):
        p.error("Missing Windows SDK environment")
    if args.sdk and args.arch == "x64" and not args.build64:
        p.error("--sdk on x64 needs --build64")
    if args.dx_lib and (not args.sdk or args.arch != "x64"):
        p.error("The graphics test requires x64 and --sdk")
    if args.dx_runtime and not args.dx_lib:
        p.error("Set --dx-lib when using --dx-runtime")
    out = args.out.resolve()
    if out.exists() and any(out.iterdir()):
        p.error("Use a new output directory")
    out.mkdir(exist_ok=True, parents=True)
    env = os.environ.copy()
    for var in ["CL", "_CL_", "LINK", "_LINK_"]:
        env.pop(var, None)
    if args.sdk:
        env["INCLUDE"] = env["INCLUDE"].rstrip(";") + ";" + winpath(args.sdk / "dx")
    host = [] if os.name == "nt" else ["wine"]
    compiler = str(Path(exe).resolve())
    flags = [
        "/nologo",
        "/O2",
        "/Ob1",
        "/EHsc",
        "/Gy",
        "/GF",
        "/GR",
        "/MT",
        "/std:c++17",
        "/Zc:inline",
        "/Gw",
        "/D_SILENCE_STDEXT_HASH_DEPRECATION_WARNINGS",
        "/D_CRT_SECURE_NO_WARNINGS",
        "/D_CRT_NONSTDC_NO_WARNINGS",
        "/D_SCL_SECURE_NO_WARNINGS",
        "/I" + winpath(HERE),
        "/I" + winpath(KIT / "source/include"),
    ]

    def test(stem, source, extra=(), libs=(), suffix=".txt"):
        executable = out / (stem + ".exe")
        cmd = (
            host
            + [compiler]
            + flags
            + list(extra)
            + [
                winpath(source),
                "/Fe" + executable.name,
                "/link",
                "/OPT:REF",
                "/OPT:ICF",
                "/MACHINE:" + args.arch,
                "/SUBSYSTEM:CONSOLE",
            ]
            + list(libs)
        )
        with (out / (stem + ".build.log")).open("wb") as f:
            compiled = subprocess.run(
                cmd, cwd=out, env=env, stdout=f, stderr=subprocess.STDOUT
            )
        if compiled.returncode:
            raise SystemExit(f"{stem} build failed. See {out}/{stem}.build.log")
        data = executable.read_bytes()
        header = struct.unpack_from("<I", data, 0x3C)[0]
        if (
            struct.unpack_from("<H", data, header + 4)[0]
            != {"x64": 0x8664, "x86": 0x14C}[args.arch]
        ):
            raise SystemExit("Unexpected test architecture")
        result = subprocess.run(
            host + [str(executable)], cwd=out, env=env, stdout=subprocess.PIPE
        )
        (out / (stem + suffix)).write_bytes(result.stdout)
        if suffix != ".csv":
            print(result.stdout.decode(errors="replace").rstrip())
        if result.returncode:
            raise SystemExit(f"{stem} failed, exit code {result.returncode}")

    unit = out / "standalone.cpp"
    unit.write_text(prepare(), encoding="utf8")
    test("gameplay", unit)
    if args.save:
        import hashlib
        import json

        def digest(path):
            with path.open("rb") as f:
                return hashlib.file_digest(f, "sha256").hexdigest()

        evidence = []
        for save in args.save:
            before = digest(save)
            result = subprocess.run(
                host + [str(out / "gameplay.exe"), winpath(save)],
                cwd=out, env=env, capture_output=True,
            )
            if digest(save) != before:
                raise SystemExit("The input file changed during the test")
            if result.returncode:
                raise SystemExit(result.stderr.decode(errors="replace").strip() or "Save check failed")
            answer = result.stdout.decode(errors="replace").strip()
            if not answer.startswith("PASS "):
                raise SystemExit("No result returned by the save test")
            print(answer)
            evidence.append({"save_sha256": before, "input_unchanged": True, "result": answer})
        (out / "save-tests.json").write_text(json.dumps(evidence, indent=2) + "\n")
    if args.arch == "x64":
        test("check_amd64", HERE / "check_amd64.cpp")
    if args.sdk:
        nxroot = args.build64 if args.arch == "x64" else args.sdk
        opts = ["/I" + winpath(nxroot / "nxh"), "/I" + winpath(args.sdk / "fmod")]
        if args.arch == "x64":
            opts.append("/DNX64")
        test("layouts", HERE / "layouts.cpp", opts, suffix=".csv")
    if args.dx_lib:
        if args.dx_runtime:
            from audit_middleware import inspect

            if inspect(args.dx_runtime)["arch"] != "AMD64":
                raise SystemExit("Expected x64 D3DX9")
            shutil.copyfile(args.dx_runtime, out / "d3dx9_36.dll")
            if os.name != "nt":
                env["WINEDLLOVERRIDES"] = "d3dx9_36=n;winemenubuilder.exe=d"
        test(
            "graphics64",
            HERE / "graphics64.cpp",
            libs=[
                winpath(args.dx_lib),
                "dinput8.lib",
                "d3d9.lib",
                "dxguid.lib",
                "user32.lib",
            ],
        )


if __name__ == "__main__":
    main()
