"""Compare the supplied PC SpeedTree DLL with the x64 bridge on this machine.

Requires Python 3.11+, the local game installation and the compiled tree tools.
The generated test inputs contain private game assets. Keep them local.
"""
import argparse
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parent


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--game", type=Path, required=True, help="Folder containing bin_ship and packages")
    cli.add_argument("--out", type=Path, required=True, help="New folder outside the game and source")
    cli.add_argument("--providers", type=Path, default=ROOT / "tree-tools",
                     help="Compiled x86 and x64 tree tools")
    args = cli.parse_args()
    if sys.version_info < (3, 11):
        cli.error("Use Python 3.11 or newer")
    base = args.out.resolve()
    if base.exists() and (not base.is_dir() or any(base.iterdir())):
        cli.error("Select an empty output folder")
    for arch in ("x86", "x64"):
        if not (args.providers / arch / "trees.exe").is_file():
            cli.error("Use the tree test kit or build both tools first. See PROVIDERS.md.")
    runner = ROOT / "providers.py"
    inputs, a, b = base / "inputs", base / "x86", base / "x64"

    def call(*cmd):
        subprocess.run([sys.executable, "-B", *cmd], check=True)

    call(runner, "prepare", "--game", args.game, "--out", inputs, "--trees-only")
    test = [runner, "test", "--trees-only", "--fixtures", inputs, "--game", args.game,
            "--providers", args.providers]
    call(*test, "--arch", "x86", "--out", a)
    call(*test, "--arch", "x64", "--out", b, "--reference", a)
    call(ROOT / "probes/compare.py", "--trees-only", "--fixtures", inputs, "--x86", a,
         "--x64", b, "--out", base / "summary")
    print("Tree comparisons passed. Reports in", base / "summary")


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        raise SystemExit(error.returncode or 1) from error
