"""Use the upstream source lists and SDK recipe to build the 5 static libraries and genuine PE import libraries."""

from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
import os
import subprocess
import library_sources as B
import linklib as L
from host import tool_command, ARCH, CODEGEN, X64, target_flags

from host import BUILD as P, SDK


def tool(cmd, *args):
    return [*tool_command(cmd), *map(str, args)]


def run(name, cmd):
    log = P / "logs" / (name + ".txt")
    with log.open("wb") as stream:
        res = subprocess.run(
            cmd, cwd=P, stdout=stream, stderr=subprocess.STDOUT, timeout=240
        )
    if res.returncode:
        raise RuntimeError(f"{name} failed, code {res.returncode}: {log}")


def rel(p):
    return os.path.relpath(p, P)


def imports():
    out = P / "lib/import"
    for dll, imports in L.import_dlls():
        stem = dll.rsplit(".", 1)[0]
        if stem.lower() in L.STOCK_DLLS:
            continue
        lines = ['LIBRARY "%s"' % dll, "EXPORTS"]
        short = []
        for i in imports:
            if i.name is None:
                lines.append("  ord%d @%d NONAME" % (i.ordinal, i.ordinal))
            else:
                name = i.name.decode()
                if L.is_c_stdcall(name):
                    short.append(name)
                else:
                    lines.append("  " + name)
        dummy = "dao_unused_" + stem
        if len(lines) == 2:
            lines.append("  " + dummy)
        d = out / (stem + ".def")
        d.write_text("\n".join(lines) + "\n", encoding="ascii")
        rawdef = out / (stem + ".def.lib")
        run(
            "def-" + stem,
            tool(
                "link",
                "/lib",
                "/nologo",
                "/machine:x86",
                "/def:" + rel(d),
                "/out:" + rel(rawdef),
            ),
        )
        members = [
            m for m in L.read_archive(rawdef) if not any(dummy in sym for sym in m[2])
        ]
        members += [
            (dll, L.short_import_object(n, dll), ["__imp_" + n, n]) for n in short
        ]
        lib = out / (stem + ".lib")
        L.write_archive(lib, members)
        if not lib.is_file():
            raise RuntimeError(stem)
        print("Import", lib.name, len(imports), "entries", flush=True)


def third_party(skip=frozenset()):
    newer = X64 and os.environ.get("DAO_PHYSX_VERSION") == "2.8.4"
    groups = [
        (
            "nxu",
            (P if X64 else SDK) / "nxu",
            sorted(f.name for f in ((P if X64 else SDK) / "nxu").glob("*.cpp")),
            ["WIN32", "NDEBUG"],
            [(P if X64 else SDK) / "nxh"],
        ),
        (
            "expat",
            SDK / "expat-1.95.7/lib",
            B.EXPAT_FILES,
            ["XML_UNICODE_WCHAR_T", "COMPILED_FROM_DSP", "XML_STATIC"],
            [],
        ),
        ("jpeg", SDK / "jpeg-6b", B.JPEG_FILES, [], [P / "jconfig"]),
        ("zlib", SDK / "zlib-1.2.3", B.ZLIB_FILES, [], []),
        ("tinyxml", SDK / "tinyxml", B.TINYXML_FILES, ["NDEBUG"], []),
    ]
    for lib, (name, folder, files, defs, incs) in zip(
        L.THIRD_PARTY_LIBS, groups, strict=True
    ):
        if name in skip:
            continue
        wd = P / "third" / name
        wd.mkdir(parents=True, exist_ok=True)
        generated = (
            Path(B.prepare_source((P if X64 else SDK) / "nxu", B.PATCH_FILE, wd))
            if name == "nxu" and not newer
            else None
        )
        flags = (
            target_flags(B.BASE_OB1)
            + [
                *CODEGEN,
                "/D_CRT_SECURE_NO_WARNINGS",
                "/D_CRT_NONSTDC_NO_WARNINGS",
            ]
            + ["/D" + d for d in defs]
            + ["/I" + rel(d) for d in [*incs, folder]]
        )

        # Expat is C. Its original literal concatenation macros rely on C lexical rules.
        if name == "expat":
            flags = [
                flag for flag in flags if flag not in ("/EHsc", "/GR", "/std:c++14", "/std:c++17")
            ] + ["/TC"]

        def build(fn):
            file = folder / fn
            if fn == "NXU_tinyxmlparser.cpp" and not newer:
                file = generated
            if name == "jpeg":
                file = wd / (file.stem + ".cpp")
                file.write_text(
                    'extern "C" {\n#include "' + fn + '"\n}\n', encoding="ascii"
                )
            obj = wd / (file.stem + ".obj")
            run(
                "compile-" + name + "-" + file.stem,
                tool("cl", *flags, "/Fo" + rel(obj), rel(file)),
            )
            return rel(obj)

        with ThreadPoolExecutor(int(os.environ.get("JOBS", "4"))) as pool:
            objs = list(pool.map(build, files))
        if name == "nxu" and newer:
            lib = lib.replace("2.8.1", "2.8.4")
        target = P / "lib/third" / lib
        run(
            "static-" + name,
            tool(
                "link", "/lib", "/nologo", "/machine:" + ARCH, "/out:" + rel(target), *objs
            ),
        )
        print(
            "Static",
            lib,
            len(objs),
            "objects",
            target.stat().st_size,
            "bytes",
            flush=True,
        )


def box3d_library(root):
    """Box3D is C17. wide8.c is its AVX2 path, chosen at run time."""
    wd = P / "third/box3d"
    wd.mkdir(parents=True, exist_ok=True)
    common = [*tool("cl"), "/nologo", "/c", "/TC", "/std:c17", "/O2", "/MT", "/Gy", "/fp:precise",
              "/D_CRT_SECURE_NO_WARNINGS", "/DNDEBUG",
              "/I" + rel(root / "include"), "/I" + rel(root / "src")]

    def build(file):
        obj = wd / (file.stem + ".obj")
        extra = ["/arch:AVX2"] if file.name == "wide8.c" else []
        run("compile-box3d-" + file.stem, [*common, *extra, "/Fo" + rel(obj), rel(file)])
        return rel(obj)

    with ThreadPoolExecutor(int(os.environ.get("JOBS", "4"))) as pool:
        objs = list(pool.map(build, sorted((root / "src").glob("*.c"))))
    target = P / "lib/third/box3d.lib"
    run("static-box3d", tool("link", "/lib", "/nologo", "/machine:x64", "/out:" + rel(target), *objs))
    print("Static box3d.lib", len(objs), "objects", flush=True)


if __name__ == "__main__":
    if not X64:
        imports()
    root = os.environ.get("DAO_BOX3D_ROOT")
    third_party(skip={"nxu"} if root else set())
    if root:
        box3d_library(Path(root))
