"""Make the private AMD64 test kit from a successful build.

Run the deployment audit and playtest from an extracted copy. Only the six
specified compiler outputs and setup materials are included. The staging
script checks the user's installed versions separately.
"""
import argparse
import hashlib
import io
import json
from pathlib import Path
import re
import sys
import zipfile

import stage64

ROOT = Path(__file__).resolve().parent
TOP = "DAO-Phase5-Windows/"
OUTPUT = TOP.rstrip("/") + ".zip"


def manifest(engine, providers, media, revision=None):
    out = engine / "out"
    report = json.loads((out / "link-summary.json").read_text(encoding="utf8"))
    stage64.require(report["architecture"] == "AMD64" and report["link_exit"] == 0 and
                    report["distinct_symbols"] == 0 and not report["other_link_errors"] and
                    not report["groups"], "Supply a successful AMD64 build")
    if revision is not None:
        stage64.require(re.fullmatch("[0-9a-f]{40}", revision), "Supply a full git commit ID")
    sources = [
        (out, stage64.ENTRY, stage64.AMD64),
        (providers / "x86", stage64.TREE, stage64.X86),
        *((media / "x64", name, stage64.AMD64) for name in stage64.MEDIA64),
        *((media / "x86", name, stage64.X86) for name in stage64.MEDIA32),
    ]
    expected = stage64.dependencies()
    original = {name.lower() for group in ("x64", "x86") for name in expected[group]}
    files = {}
    hashes = {}
    for folder, name, arch in sources:
        stage64.require(name.lower() not in original and name not in hashes, "Unexpected payload name")
        path = folder / name
        stage64.check_pe(path, arch)
        content = path.read_bytes()
        files["payload/" + name] = content
        hashes[name] = hashlib.sha256(content).hexdigest()
    stage64.require(len(hashes) == 6, "Expected six compiled files")
    files["payload.json"] = (json.dumps(hashes, indent=2, sort_keys=True) + "\n").encode("ascii")
    files["dependencies.json"] = (ROOT / "evidence/linked/dependencies.json").read_bytes()
    files["stage64.py"] = (ROOT / "stage64.py").read_bytes()
    files["README.md"] = (ROOT / "PLAY64.md").read_bytes()
    files["LICENSE.txt"] = (ROOT / "source/LICENSE").read_bytes()
    files["BUILD.txt"] = (
        "DAO Phase 5 private AMD64 test build\r\n"
        f"Source revision {revision or 'unspecified'}\r\n"
        "Read README.md before staging. Keep the corresponding source kit separately.\r\n"
        "An installed game and matching legacy runtimes are required.\r\n"
    ).encode("ascii")
    return files


def package(files, output):
    archive = io.BytesIO()
    with zipfile.ZipFile(archive, "w") as target:
        for name, data in sorted(files.items()):
            # Fixed entry attributes avoid embedding build paths and file times.
            item = zipfile.ZipInfo(TOP + name)
            item.create_system = 3
            item.external_attr = 0o100644 << 16
            target.writestr(item, data, zipfile.ZIP_DEFLATED, compresslevel=9)
    with zipfile.ZipFile(archive, "r") as check:
        for name, data in files.items():
            stage64.require(check.read(TOP + name) == data, "Archive verification failed for " + name)
    with output.open("xb") as dest:
        dest.write(archive.getbuffer())
    return stage64.sha(output)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("engine", "providers", "media"):
        p.add_argument("--" + name, type=Path, required=True)
    p.add_argument("--out", type=Path, default=Path(OUTPUT), help="New ZIP file in an existing directory")
    p.add_argument("--revision", help="Full source revision from git rev-parse HEAD")
    args = p.parse_args()
    files = manifest(args.engine, args.providers, args.media, args.revision)
    print(package(files, args.out), args.out)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError) as e:
        sys.exit(str(e))
