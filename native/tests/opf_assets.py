"""Compare local fallback .opf collections to their optimized PC area data in memory."""

from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "probes"))
from game_data import Gff, require


def main(root, tester):
    paths = sorted((Path(root) / "packages/core/env").glob("*.opf"))
    require(paths, "No PC fallback collections found")
    for path in paths:
        binary = Gff(path.with_suffix(".arl").read_bytes()).area()
        require(binary and binary[1], f"No optimized collection for {path.name}")
        subprocess.run([tester, str(path)], input=binary[1], check=True)
    print(f"Compared {len(paths)} OPF files to binary area collections")


if __name__ == "__main__":
    main(*sys.argv[1:])
