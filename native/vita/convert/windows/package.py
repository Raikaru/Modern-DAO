"""Package only the seven converter files, even when a kit has private data."""

import argparse
import hashlib
from pathlib import Path
import struct
import zipfile

FILES = {
    "Build-Areas.cmd": None,
    "Windows-Converter.txt": None,
    "Converter-Notices.txt": None,
    "Converter-GPLv3.txt": None,
    "dao_vita_convert.exe": 0x8664,
    "dao_tree_cache.exe": 0x8664,
    "dao-speedtree-x86.exe": 0x14C,
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tools", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    content = {}
    for name, machine in FILES.items():
        file = args.tools/name
        if not file.is_file() or file.is_symlink():
            parser.error("Missing regular converter file " + name)
        data = file.read_bytes()
        if machine:
            pe, = struct.unpack_from("<I", data, 60)
            if data[:2] != b"MZ" or struct.unpack_from("<4sH", data, pe) != (b"PE\0\0", machine):
                parser.error("Wrong architecture for " + name)
        else:
            data.decode("utf-8")
        content[name] = data
    with zipfile.ZipFile(args.output, "x") as archive:
        for name, data in content.items():
            entry = zipfile.ZipInfo(name)
            entry.create_system = 0
            entry.external_attr = 0x20
            archive.writestr(entry, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)
    with zipfile.ZipFile(args.output) as archive:
        if set(archive.namelist()) != set(FILES) or archive.testzip() is not None:
            raise RuntimeError("Incomplete converter archive")
    print(args.output.name, args.output.stat().st_size, hashlib.sha256(args.output.read_bytes()).hexdigest())


if __name__ == "__main__":
    main()
