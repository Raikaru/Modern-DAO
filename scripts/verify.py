"""Verify one Phase 2 MSVC x86 candidate and its debug files without launching it."""

from __future__ import annotations

import argparse
import collections
import hashlib
import json
import math
from pathlib import Path
import re
import struct
import sys
import uuid

import pefile


def require(ok, message):
    if not ok:
        raise ValueError(message)


def sha256(p):
    with p.open("rb") as fh:
        return hashlib.file_digest(fh, "sha256").hexdigest()


def pdb_identity(p):
    """Read the PDB info stream from an MSF 7.00 symbol file."""
    with p.open("rb") as fh:
        require(
            fh.read(32).startswith(b"Microsoft C/C++ MSF 7.00\r\n"),
            "Invalid PDB header",
        )
        bs, _, blocks, length, _, index = struct.unpack("<6I", fh.read(24))
        require(
            bs in (512, 1024, 2048, 4096, 8192) and blocks * bs == p.stat().st_size,
            "PDB truncated",
        )

        def read_block(n):
            require(0 < n < blocks, "Invalid PDB block index")
            fh.seek(n * bs)
            return fh.read(bs)

        count = math.ceil(length / bs)
        require(0 < count <= bs // 4, "Unsupported PDB directory")
        pages = struct.unpack_from(f"<{count}I", read_block(index))
        directory = b"".join(read_block(n) for n in pages)[:length]
        total = struct.unpack_from("<I", directory)[0]
        require(1 < total < len(directory) // 4, "Invalid PDB stream count")
        sizes = struct.unpack_from(f"<{total}I", directory, 4)
        skip = 0 if sizes[0] == 0xFFFFFFFF else math.ceil(sizes[0] / bs)
        require(28 <= sizes[1] < 0xFFFFFFFF, "PDB has no info stream")
        first = struct.unpack_from("<I", directory, 4 * (1 + total + skip))[0]
        _, _, age, guid = struct.unpack_from("<III16s", read_block(first))
        return str(uuid.UUID(bytes_le=guid)), age


def get_imports(pe):
    return collections.Counter(
        (
            dll.dll.decode("ascii").lower(),
            fn.name.decode("ascii") if fn.name else "#" + str(fn.ordinal),
        )
        for dll in pe.DIRECTORY_ENTRY_IMPORT
        for fn in dll.imports
    )


def get_resources(pe):
    values = {}
    for kind in pe.DIRECTORY_ENTRY_RESOURCE.entries:
        for name in kind.directory.entries:
            for lang in name.directory.entries:
                table = lang.data.struct
                data = pe.get_data(table.OffsetToData, table.Size)
                require(len(data) == table.Size, "Truncated resource")
                idx = (kind.id, name.id, lang.id, table.CodePage)
                require(idx not in values, "Duplicate resource")
                values[idx] = hashlib.sha256(data).hexdigest()
    return values


def get_identity(pe):
    rsds = [e.struct for e in pe.DIRECTORY_ENTRY_DEBUG if e.struct.Type == 2]
    require(len(rsds) == 1, "Expected one CodeView identity")
    entry = rsds[0]
    data = pe.get_data(entry.AddressOfRawData, entry.SizeOfData)
    magic, guid, age = struct.unpack_from("<4s16sI", data)
    require(magic == b"RSDS", "Invalid CodeView data")
    return str(uuid.UUID(bytes_le=guid)), age


def validate_runtime(dir_path, imports):
    by_name = {p.name.lower(): p for p in dir_path.iterdir() if p.is_file()}
    required = {
        "fmod_event.dll",
        "fmodex.dll",
        "binkw32.dll",
        "umbra.dll",
        "speedtreert.dll",
        "nxcharacter.dll",
        "nxcooking.dll",
    }
    results = {}
    for name in sorted(required):
        require(name in by_name, f"Missing {name} in test bin_ship")
        with pefile.PE(str(by_name[name]), fast_load=True) as dll:
            require(dll.FILE_HEADER.Machine == 0x14C, f"{name} must be x86")
            dll.parse_data_directories([0])
            exports = set()
            for sym in dll.DIRECTORY_ENTRY_EXPORT.symbols:
                if sym.name:
                    exports.add(sym.name.decode("ascii"))
                exports.add("#" + str(sym.ordinal))
            expected = {fn for mod, fn in imports if mod == name}
            require(
                expected and not (expected - exports), f"Incompatible exports in {name}"
            )
            results[name] = len(expected)
    return results


def check(folder, reference=None, runtime=None):
    exe, symbols, link_map = (
        folder / ("DAOrigins." + ext) for ext in ("exe", "pdb", "map")
    )
    result = {
        "files": {
            p.name: {"bytes": p.stat().st_size, "sha256": sha256(p)}
            for p in (exe, symbols, link_map)
        }
    }
    with pefile.PE(str(exe), fast_load=True) as pe:
        pe.parse_data_directories([0, 1, 2, 6, 9, 10])
        h, o = pe.FILE_HEADER, pe.OPTIONAL_HEADER
        require(
            h.Machine == 0x14C and o.Magic == 0x10B and o.Subsystem == 2,
            "Expected x86 Windows GUI",
        )
        require(
            o.MajorLinkerVersion == 14,
            "Expected MSVC 14.x linker",
        )
        require(
            h.Characteristics & 0x20 and not h.Characteristics & 0x1,
            "Expected large-address-aware image with relocations",
        )
        imports = get_imports(pe)
        resources = get_resources(pe)
        modules = {mod for mod, _ in imports}
        require(len(resources) == 23, "Expected all 23 supplied resources")
        require(
            {
                "d3d9.dll",
                "d3dx9_36.dll",
                "physxloader.dll",
                "fmod_event.dll",
                "fmodex.dll",
                "binkw32.dll",
                "umbra.dll",
                "speedtreert.dll",
                "nxcharacter.dll",
                "nxcooking.dll",
            }
            <= modules,
            "A required runtime dependency is missing",
        )
        require(o.DllCharacteristics & 0x140 == 0x140, "Expected ASLR and NX enabled")
        tls = pe.DIRECTORY_ENTRY_TLS.struct
        tls_bytes = tls.EndAddressOfRawData - tls.StartAddressOfRawData
        require(tls_bytes > 0, "Expected static thread-local storage")
        require(
            pe.DIRECTORY_ENTRY_LOAD_CONFIG.struct.ProcessAffinityMask == 3,
            "Incorrect load configuration",
        )
        entry = o.ImageBase + o.AddressOfEntryPoint
        guid, age = get_identity(pe)
        require((guid, age) == pdb_identity(symbols), "Mismatched PDB identity or age")
        entries = link_map.read_text("latin-1")
        stamp = re.search(r"(?im)^\s*Timestamp is ([0-9a-f]+)", entries)
        require(
            stamp and int(stamp[1], 16) == h.TimeDateStamp,
            "MAP timestamp differs from the PE",
        )
        startup = re.search(
            r"(?m)\s_WinMainCRTStartup\s+([0-9a-fA-F]{8})\s+f\s", entries
        )
        require(startup and int(startup[1], 16) == entry, "MAP entry point mismatch")
        require(
            re.search(r"\s_WinMain@16\s+[0-9a-fA-F]{8}\s+f\s+WinMain.cpp.obj", entries),
            "WinMain object missing",
        )
        result.update(
            machine="i386",
            linker=f"{o.MajorLinkerVersion}.{o.MinorLinkerVersion:02}",
            entry=f"0x{entry:08X}",
            pdb_guid=guid,
            pdb_age=age,
            dll_count=len(modules),
            imports=sum(imports.values()),
            resources=len(resources),
            tls_bytes=tls_bytes,
            exports=len(pe.DIRECTORY_ENTRY_EXPORT.symbols),
            affinity_mask=3,
        )
        if reference:
            require(
                sha256(exe) != sha256(reference),
                "Retail and candidate must be separate executables",
            )
            with pefile.PE(str(reference), fast_load=True) as original:
                original.parse_data_directories([1, 2])
                retail_imports = get_imports(original)
                # The current CRT uses newer system APIs. Compare vendor interfaces independently.
                vendor = {
                    "d3dx9_36.dll",
                    "fmodex.dll",
                    "fmod_event.dll",
                    "nxcharacter.dll",
                    "nxcooking.dll",
                    "physxloader.dll",
                    "speedtreert.dll",
                    "binkw32.dll",
                    "umbra.dll",
                }
                added = sorted(
                    mod + "!" + func
                    for (mod, func) in imports.keys() - retail_imports.keys()
                    if mod in vendor
                )
                require(not added, "Unexpected middleware imports: " + ", ".join(added))
                result.update(
                    added_dlls=sorted(modules - {mod for mod, _ in retail_imports}),
                    removed_dlls=sorted({mod for mod, _ in retail_imports} - modules),
                    extra_middleware_imports=added,
                )
                require(get_resources(original) == resources, "Resources differ")
            result.update(
                retail_sha256=sha256(reference),
                imports_identical=(retail_imports == imports),
                resources_identical=True,
            )
        if runtime:
            result["runtime_exports_used"] = validate_runtime(runtime, imports)
    return result


def main():
    arg = argparse.ArgumentParser(description=__doc__)
    arg.add_argument(
        "directory",
        type=Path,
        help="Folder with DAOrigins.exe, DAOrigins.map and DAOrigins.pdb",
    )
    arg.add_argument(
        "--reference",
        type=Path,
        help="Compare import names and resources against the original 1.05 executable",
    )
    arg.add_argument(
        "--bin-dir",
        type=Path,
        help="Check the seven game DLLs in an installed bin_ship",
    )
    args = arg.parse_args()
    try:
        report = check(args.directory, args.reference, args.bin_dir)
    except (
        ValueError,
        OSError,
        pefile.PEFormatError,
        struct.error,
        AttributeError,
    ) as exc:
        print("Verification failed. " + str(exc), file=sys.stderr)
        return 1
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
