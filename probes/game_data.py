"""Collect private test inputs from a local DAO PC installation.

Only uncompressed ERF V2.0 tables, selected GFF V4.0 fields and SPT/WND
resources are read. Keep the generated files outside the source checkout.
"""

import argparse
import ast
import math
import re
from collections import Counter
import hashlib
import json
from pathlib import Path
import struct

NULL = 0xffffffff


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def entries(file, trees_only=False):
    extensions = {"spt", "wnd"} if trees_only else {"phy", "mmh", "spt", "wnd"}
    length = file.stat().st_size
    with file.open("rb") as stream:
        h = stream.read(32)
        if h[:16] != "ERF V2.0".encode("utf-16le"):
            return
        count = struct.unpack_from("<I", h, 16)[0]
        end = 32 + count * 72
        require(end <= length, "Bad ERF table")
        for raw, at, size in struct.iter_unpack("<64sII", stream.read(count * 72)):
            name = raw.decode("utf-16le").split("\0", 1)[0]
            if name.rsplit(".", 1)[-1].lower() in extensions:
                require(end <= at <= length - size, "Bad ERF resource span")
                stream.seek(at)
                yield name, stream.read(size)


def archives(root):
    for part in ("packages/core", "modules/single player"):
        for path in sorted((root / part).rglob("*")):
            if path.suffix.lower() in (".erf", ".rim") and path.is_file():
                yield path


class Gff:
    def __init__(self, blob):
        require(blob[:12] == b"GFF V4.0PC  ", "Expected GFF V4.0 for PC")
        count, self.base = struct.unpack_from("<II", blob, 20)
        end = 28 + 16 * count
        require(end <= self.base <= len(blob), "Bad GFF template table")
        self.data = memoryview(blob)[self.base:]
        self.records = []
        for tag, number, at, width in struct.iter_unpack("<4sIII", blob[28:end]):
            table = {}
            if number:
                require(end <= at <= self.base - number * 12, "Bad GFF field table")
                for key, kind, offset in struct.iter_unpack("<III", blob[at:at+number*12]):
                    table[key] = (kind, offset)
            self.records.append((tag, width, table))

    def field(self, idx, pos, key):
        tag, width, fields = self.records[idx]
        require(0 <= pos <= len(self.data) - width, "Invalid " + str(tag) + " record")
        kind, offset = fields[key]
        require(offset <= width, "Bad GFF offset")
        return kind, pos + offset

    def word(self, at):
        return struct.unpack_from("<I", self.data, at)[0]

    def blob(self, idx, pos, key):
        kind, location = self.field(idx, pos, key)
        require(kind == 0x80000000, "Expected a byte list")
        offset = self.word(location)
        if offset == NULL:
            return None
        size = self.word(offset)
        start = offset + 4
        require(start <= len(self.data) - size, "Bad GFF byte list")
        return self.base + start, bytes(self.data[start:start+size])

    def area(self):
        idx, pos = 0, 0
        # AREA -> ARPA -> NAVI -> SPHY -> EnvStatPhysData
        for key in (3020, 3110, 3744):
            if key not in self.records[idx][2]:
                return None
            kind, pos = self.field(idx, pos, key)
            require(kind >> 16 == 0x4000, "Expected inline area structure")
            idx = kind & 0xffff
        return self.blob(idx, pos, 3745)

    def meshes(self):
        todo = [(0, 0)]
        visited = set()
        while todo:
            idx, pos = todo.pop()
            if (idx, pos) in visited:
                continue
            visited.add((idx, pos))
            tag, width, fields = self.records[idx]
            if tag in (b"cvxs", b"mshs", b"nclt"):
                item = self.blob(idx, pos, 6232 if tag == b"nclt" else 6077)
                if item and item[1]:
                    yield tag, item
            # MMHChildren and MMHShapeTypeStruct are generic structures.
            for key in (6999, 6998):
                if key not in fields:
                    continue
                kind, at = self.field(idx, pos, key)
                if kind == 0xa000ffff:
                    at = self.word(at)
                    if at == NULL:
                        continue
                    n, at = self.word(at), at + 4
                elif kind == 0x2000ffff:
                    n = 1
                else:
                    raise ValueError("Unknown child format " + hex(kind))
                require(at <= len(self.data) - n * 8, "Invalid generic list")
                for child, start in struct.iter_unpack("<II", self.data[at:at+n*8]):
                    if start != NULL and child >> 16 == 0x4000:
                        todo.append((child & 0xffff, start))


def wind_inputs(dest, entries):
    """Read exactly the fields used by CSpeedTreeWind and ChunkManager."""
    source = Path(__file__).resolve().parents[1] / "source/src/Rendering/SpeedTreeForest.cpp"
    body = source.read_text(encoding="utf8").split(
        "void GraphicsStructures::SpeedTreeLibrary::LoadWinds(", 1
    )[1].split("int len =", 1)[0]
    lines = re.findall(r'<< (".*")', body)
    config = "".join(ast.literal_eval(s) for s in lines).encode("ascii")
    require(config.startswith(b"NumWindMatricesAndLeafAngles 6 8 "), "Check SpeedTree wind recipe")
    (dest / "wind.txt").write_bytes(config)
    with (dest / "wind.bin").open("wb") as out:
        for entry in entries:
            gff = Gff((dest / entry["file"]).read_bytes())
            require(gff.records[0][0] == b"WIND", "Expected wind record")

            def value(key, default=0.0):
                if key not in gff.records[0][2]:
                    return default
                kind, pos = gff.field(0, 0, key)
                require(kind == 8, "Expected float wind field")
                return struct.unpack_from("<f", gff.data, pos)[0]

            kind, pos = gff.field(0, 0, 22004)
            require(kind == 10, "Expected direction vector")
            direction = struct.unpack_from("<3f", gff.data, pos)
            # The game reads LvlWindSptGustFrequency (3730) per minute.
            # WndGustFrequency (22014) is a different field.
            strength, low, high = value(22003), value(22010), value(22011)
            minimum, maximum = value(22012), value(22013)
            values = (strength, *direction, low, max(low, high), value(3730, 9.96) / 60.0,
                      minimum, max(minimum, maximum))
            require(all(map(math.isfinite, values)), "Non-finite wind value")
            out.write(struct.pack("<9f", *values))


def describe(name, data):
    return dict(resource=name, size=len(data), sha256=hashlib.sha256(data).hexdigest())


def collect(root, dest, trees_only=False):
    require((root / "packages/core").is_dir(), "Select the folder containing packages/core")
    if dest.exists() and any(dest.iterdir()):
        raise ValueError("Choose an empty output folder")
    dest.mkdir(exist_ok=True, parents=True)
    meta = {kind: [] for kind in ("areas", "cooked", "trees", "wind")}
    for path in ([] if trees_only else sorted((root / "packages/core/env").glob("*.arl"))):
        area = Gff(path.read_bytes()).area()
        if not area or not area[1]:
            continue
        at, stream = area
        length, nxsize = struct.unpack_from("<II", stream)
        require(length == len(stream) and stream[8:18] == b"NXUSTREAM\0", "Expected static physics")
        endian, sdk, version = struct.unpack_from("<BII", stream, 18)
        require(endian == 0, "Expected little-endian NXU")
        actors = struct.unpack_from("<I", stream, 8 + nxsize)[0]
        shapes = struct.unpack_from("<I", stream, 12 + nxsize + actors * 16)[0]
        require(16 + nxsize + 16 * actors + 12 * shapes == length, "Bad area metadata length")
        file = "area%04d.bin" % len(meta["areas"])
        meta["areas"].append(dict(describe(path.name, stream), file=file, actors=actors,
                                  shapes=shapes, offset=at, sdk=sdk, schema=version))
        (dest / file).write_bytes(stream)

    with (dest / "meshes.bin").open("wb") as f:
        for path in archives(root):
            for name, raw in entries(path, trees_only):
                ext = name.lower().rsplit(".", 1)[-1]
                if ext in ("spt", "wnd"):
                    group = "trees" if ext == "spt" else "wind"
                    file = "%s%04d.%s" % (group, len(meta[group]), ext)
                    (dest / file).write_bytes(raw)
                    meta[group].append(dict(describe(name, raw), file=file, archive=path.name))
                    continue
                if b"NXS" not in raw:
                    continue
                # Check table-based coverage against the embedded mesh signatures.
                ranges = {}
                for kind, (start, payload) in Gff(raw).meshes():
                    require(payload[:3] == b"NXS" and len(payload) >= 12, "Bad cooked mesh")
                    ranges[start] = (kind, payload)
                for signature in (b"NXS\1MESH", b"NXS\1CLTH", b"NXS\1CVXM"):
                    require(raw.count(signature) == sum(
                        p.startswith(signature) for _, p in ranges.values()
                    ), "Unaccounted cooked resource in " + name)
                for start, (kind, payload) in sorted(ranges.items()):
                    tag = payload[4:8]
                    require(tag in (b"MESH", b"CLTH", b"CVXM"), "Unknown mesh format")
                    meta["cooked"].append(dict(describe(name, payload), archive=path.name, offset=start,
                                               kind=tag.decode(), template=kind.decode()))
                    f.write(struct.pack("<4sI", tag, len(payload)))
                    f.write(payload)
    require(meta["trees"] and meta["wind"], "No tree or wind records found in PC archives")
    if not trees_only:
        require(meta["areas"] and meta["cooked"], "No area or cooked mesh data found")
    wind_inputs(dest, meta["wind"])
    (dest / "manifest.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf8")
    print("Resources", {name:len(entries) for name,entries in meta.items()})
    print("Cooked streams", dict(Counter(r["kind"] for r in meta["cooked"])))
    print("Area SDKs", dict(Counter(r["sdk"] for r in meta["areas"])))
    print("Actor and shape records", sum(x["actors"] for x in meta["areas"]),
          sum(x["shapes"] for x in meta["areas"]))


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--game", type=Path, required=True)
    cli.add_argument("--out", type=Path, required=True)
    cli.add_argument("--trees-only", action="store_true")
    args = cli.parse_args()
    collect(args.game, args.out, args.trees_only)
