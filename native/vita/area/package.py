"""Verify the release and assemble a PC kit. The default has no game data."""
import argparse
import hashlib
from pathlib import Path
import struct
import zipfile
import zlib


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def require(ok, message):
    if not ok:
        raise ValueError(message)


def application_version(sfo):
    # VitaSDK generates two version fields. VERSION describes the base
    # package and can stay 01.00 after APP_VER changes.
    magic, _, keys, values, count = struct.unpack_from("<4s4I", sfo)
    require(magic == b"\0PSF" and 20+16*count <= keys <= values <= len(sfo), "bad title table")
    fields = {}
    for i in range(count):
        key, kind, n, capacity, offset = struct.unpack_from("<HHIII", sfo, 20+16*i)
        require(keys+key < values and n <= capacity and values+offset+n <= len(sfo), "bad title field")
        if kind == 0x204:
            name = sfo[keys+key:values].split(b"\0", 1)[0]
            require(name not in fields, "duplicate title field")
            fields[name] = sfo[values+offset:values+offset+n].rstrip(b"\0")
    require(fields.get(b"TITLE_ID") == b"DAOA60001" and fields.get(b"TITLE") == b"DAO Trail",
            "unexpected title")
    require(fields.get(b"APP_VER") in (b"01.00", b"01.01", b"01.02", b"01.03", b"01.04"), "unexpected version")
    return fields[b"APP_VER"]


def package(options):
    vpk = options.vpk.read_bytes()
    with zipfile.ZipFile(options.vpk) as app:
        items = app.namelist()
        require(app.testzip() is None and len(set(items)) == len(items), "invalid package")
        require(all(x.startswith(("licenses/", "sce_sys/")) or x == "eboot.bin" for x in items),
                "unexpected VPK entry")
        require(all(x.endswith((".txt", ".sfo", ".xml", ".png")) or x == "eboot.bin" for x in items),
                "unexpected VPK type")
        release = application_version(app.read("sce_sys/param.sfo"))
        max_version = {b"01.00": 2, b"01.01": 3, b"01.02": 4, b"01.03": 4, b"01.04": 5}[release]
        require(app.read("eboot.bin")[:4] == b"SCE\0", "missing Vita SELF")
        for notice in ("ClassiCube", "box3d", "newlib", "libgloss", "vita-headers", "gcc-exception"):
            require(len(app.read("licenses/" + notice + ".txt")) > 500, "license not found")
    helper = options.companion.read_bytes()
    require(helper[:2] == b"MZ" and sha256(vpk).encode() in helper, "mismatched Windows companion")
    instructions = Path(__file__).resolve().parent.parent / "bridge" / "Trail-Start.txt"
    kit = {"dao-area.vpk": vpk, "Vita-Link.exe": helper, "Go-LICENSE.txt": options.go_license.read_bytes(),
           "Start-Here.txt": instructions.read_text(encoding="ascii").replace("\n", "\r\n").encode()}
    if options.private_data:
        for name in ("forest", "ruins", "denerim"):
            dav = (options.private_data / (name + ".dav")).read_bytes()
            collision = (options.private_data / (name + ".bin")).read_bytes()
            version, = struct.unpack_from("<I", dav, 8)
            require(dav[:8] == b"DAOVITA\0" and 2 <= version <= max_version, "area version")
            require(max_version > 2 or collision[:4] != b"DCPK", "packed collision needs a newer VPK")
            require(struct.unpack_from("<II", dav, 124) == (len(collision), zlib.crc32(collision)), "area CRC")
            kit[f"data/{name}.dav"] = dav
            kit[f"data/{name}.bin"] = collision
        print("PRIVATE KIT includes game data. Keep it on the owner's devices and private storage.")
    kit["SHA256SUMS.txt"] = "".join(sha256(data)+"  "+name+"\r\n" for name, data in kit.items()).encode()
    with zipfile.ZipFile(options.output, "x", zipfile.ZIP_DEFLATED, compresslevel=6) as archive:
        for name, data in kit.items():
            item = zipfile.ZipInfo("DAO-Trail/" + name)
            item.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(item, data)
    with zipfile.ZipFile(options.output) as archive:
        require(len(archive.namelist()) == len(kit) and archive.testzip() is None, "PC kit damaged")
        for name, data in kit.items():
            require(archive.read("DAO-Trail/" + name) == data, "PC kit mismatch")
    print("VPK", len(vpk), sha256(vpk))
    print("ZIP", options.output.stat().st_size, sha256(options.output.read_bytes()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for arg in ("vpk", "companion", "go_license", "output"):
        parser.add_argument(arg, type=Path)
    parser.add_argument("--private-data", type=Path, help="local use only, include the six converted files")
    package(parser.parse_args())
