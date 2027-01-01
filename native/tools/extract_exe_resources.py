#!/usr/bin/env python3
"""Copy the icon and version details of the user's own DAOrigins.exe.

Writes a Windows .res file for windres. The artwork is read at build time and
is never stored in the repository.
"""
import struct
import sys

RT_ICON, RT_GROUP_ICON, RT_VERSION = 3, 14, 16


def resources(image):
    """Yield (type, name, language, data) for each resource in a PE image."""
    pe = struct.unpack_from("<I", image, 0x3C)[0]
    if image[:2] != b"MZ" or image[pe : pe + 4] != b"PE\0\0":
        raise SystemExit("not a Windows executable")
    count, optional_size = struct.unpack_from("<H12xH", image, pe + 6)
    optional = pe + 24
    directory = optional + (112 if struct.unpack_from("<H", image, optional)[0] == 0x20B else 96)
    root_rva = struct.unpack_from("<I", image, directory + 2 * 8)[0]
    sections = [struct.unpack_from("<8x4I", image, optional + optional_size + 40 * i) for i in range(count)]

    def offset(rva):
        for virtual_size, address, raw_size, raw in sections:
            if address <= rva < address + max(virtual_size, raw_size):
                return raw + rva - address
        raise SystemExit("resource outside the executable's sections")

    root = offset(root_rva)

    def entries(at):
        named, numbered = struct.unpack_from("<12x2H", image, at)
        for i in range(named + numbered):
            name, child = struct.unpack_from("<2I", image, at + 16 + 8 * i)
            if name & 0x80000000:
                start = root + (name & 0x7FFFFFFF)
                length = struct.unpack_from("<H", image, start)[0]
                name = image[start + 2 : start + 2 + 2 * length].decode("utf-16-le")
            yield name, root + (child & 0x7FFFFFFF)

    for kind, names in entries(root):
        for name, languages in entries(names):
            for language, leaf in entries(languages):
                rva, size = struct.unpack_from("<2I", image, leaf)
                start = offset(rva)
                yield kind, name, language, image[start : start + size]


def identifier(value):
    if isinstance(value, int):
        return struct.pack("<2H", 0xFFFF, value)
    return (value + "\0").encode("utf-16-le")


def entry(kind, name, language, data):
    names = identifier(kind) + identifier(name)
    names += b"\0" * (-len(names) % 4)
    header = names + struct.pack("<IHHII", 0, 0x1030, language, 0, 0)
    return struct.pack("<2I", len(data), 8 + len(header)) + header + data + b"\0" * (-len(data) % 4)


def main(source, output):
    with open(source, "rb") as stream:
        image = stream.read()
    wanted = [r for r in resources(image) if r[0] in (RT_ICON, RT_GROUP_ICON, RT_VERSION)]
    if not any(r[0] == RT_GROUP_ICON for r in wanted):
        raise SystemExit(f"{source} has no icon")
    empty = struct.pack("<2I", 0, 32) + identifier(0) + identifier(0) + bytes(16)
    with open(output, "wb") as stream:
        stream.write(empty + b"".join(entry(*r) for r in wanted))


if __name__ == "__main__":
    main(*sys.argv[1:])
