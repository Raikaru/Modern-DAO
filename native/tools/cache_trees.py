"""Prepare private static tree data once using the existing x86 helper.

Run with the user's local game installation, helper and DLL. Keep this cache
outside the source tree. Only the preparation step needs Windows or Wine.
"""
import argparse
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "probes"))
from game_data import archives, entries, require

PROTOCOL = 0x10002
LIMIT = 64 * 1024 * 1024
TREE_DLL = "c3a26d2f68ff00424877b68e624aa03b57f06ca1d7f096a5021b9e6aa8d83018"


def word(*args):
    return struct.pack("<" + "I" * len(args), *args)


class Worker:
    def __init__(self, process):
        self.process = process

    def call(self, op, payload=b"", handle=1):
        p = self.process
        require(len(payload) <= LIMIT, "Tree request too large")
        p.stdin.write(word(PROTOCOL, op, handle, len(payload)) + payload)
        p.stdin.flush()
        header = p.stdout.read(16)
        require(len(header) == 16, "Check the worker and its DLLs")
        version, reply, obj, length = struct.unpack("<4I", header)
        require(version == PROTOCOL and length <= LIMIT, "Invalid tree response")
        data = p.stdout.read(length)
        require(len(data) == length, "Incomplete tree response")
        if reply == 0xffffffff:
            raise RuntimeError(data[8:].decode("utf-8", errors="replace"))
        require(obj == handle and reply == op, "Unexpected tree response")
        return data

    def prepare(self):
        defaults = self.call(1, handle=0)
        require(defaults[:4] == word(4), "Expected x86 worker")
        self.call(23, word(6), 0)  # wind matrix count
        self.call(24, word(1), 0)  # flip texture coordinates
        self.call(25, word(1), 0)  # enable distant billboards
        return defaults

    def compute(self, source, defaults):
        # SpeedTreeModel::Compute uses seed 1 and composite textures.
        self.call(2)
        require(self.call(4, word(len(source)) + source) == word(1), "Cannot load model")
        for op in range(7, 13):
            self.call(op, word(0))
        self.call(6, struct.pack("<ff", -1, -1))
        require(self.call(5, word(1, 1, 0)) == word(1), "Cannot compute model")
        self.call(13, word(1))
        parts = [defaults, self.call(18), self.call(20)]
        parts.extend(self.call(19, word(mask)) for mask in (1, 2, 4, 8))
        # Keep a sampled LOD table for the static native viewer. Exact
        # run-time transitions in the DLL can fall between samples.
        queries = [struct.pack("<If", 1, i/256) for i in range(257)]
        parts.append(self.call(36, word(len(queries)) + b"".join(queries), 0))
        self.call(3)
        return b"DAOTREE1" + word(PROTOCOL, len(source), len(parts)) + source + b"".join(
            word(len(part)) + part for part in parts)


def build(root, folder, process):
    worker = Worker(process)
    defaults = worker.prepare()
    count = size = 0
    for file in archives(root):
        for name, source in entries(file, trees_only=True):
            if not name.lower().endswith(".spt"):
                continue
            # The checksum selects a candidate. Readers also compare the
            # original bytes, so a colliding name cannot change a model.
            path = folder / f"{zlib.crc32(source):08x}.tree"
            if path.exists():
                require(path.read_bytes()[20:20+len(source)] == source, "Cache key collision")
                continue
            data = worker.compute(source, defaults)
            with path.open("xb") as out:
                out.write(data)
            count += 1
            size += len(data)
    require(count, "No tree inputs in this installation")
    print(f"cached_models={count} bytes={size}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", type=Path, required=True)
    parser.add_argument("--worker", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True, help="New private directory")
    parser.add_argument("--wine", default=None if os.name == "nt" else "wine")
    args = parser.parse_args()
    exe = args.worker.resolve(strict=True)
    libraries = [p for p in exe.parent.iterdir() if p.name.lower() == "speedtreert.dll"]
    require(len(libraries) == 1 and hashlib.sha256(libraries[0].read_bytes()).hexdigest() == TREE_DLL,
            "The worker needs the supported PC 4.1 DLL alongside its executable")
    args.out.mkdir(mode=0o700, parents=True, exist_ok=False)
    prefix = [args.wine] if args.wine else []
    with subprocess.Popen([*prefix, str(exe), "--stdio"], cwd=exe.parent,
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as process:
        try:
            build(args.game, args.out, process)
            process.stdin.close()
            require(process.wait(timeout=10) == 0, "Worker failed at shutdown")
        finally:
            if process.poll() is None:
                process.kill()


if __name__ == "__main__":
    main()
