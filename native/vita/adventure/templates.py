"""Package original hero and area creature records for a save-free campaign."""
from pathlib import Path
import re
import struct
import zlib


def write_templates(destination: Path, hero: Path, areas):
    """Write DVO1 with a zero snapshot count followed by named template records."""
    sources = [("", hero)] + sorted(areas)
    if not 2 <= len(sources) <= 1025:
        raise ValueError("a new game needs 1 to 1024 area template packs")
    header = bytearray(struct.pack("<4sIII", b"DVO1", 0, 1, len(sources)))
    records = []
    size = len(header) + 40*len(sources)
    seen = set()
    for index, (key, source) in enumerate(sources):
        if index and (not re.fullmatch(r"[a-z0-9_-]{1,32}", key) or key in seen):
            raise ValueError("invalid or duplicate area template")
        seen.add(key)
        if source.is_symlink() or not source.is_file() or not 8 <= source.stat().st_size <= 8 << 20:
            raise ValueError("invalid source object size")
        with source.open("rb") as stream:
            record = stream.read((8 << 20) + 1)
        if not 8 <= len(record) <= 8 << 20 or record[:4] != (b"DVT1" if index else b"DVH1"):
            raise ValueError("expected hero and area templates")
        size += len(record)
        if size > 16 << 20:
            raise ValueError("new game object catalog exceeds 16 MiB")
        header.extend(struct.pack("<32sII", key.encode("ascii"), len(record), zlib.crc32(record)))
        records.append(record)
    with destination.open("xb") as stream:
        stream.write(header)
        stream.writelines(records)
