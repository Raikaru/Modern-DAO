"""Call the user's 64-bit FMOD Ex libraries from a MinGW build.

FMOD's C++ interface is exported with Microsoft names, which MinGW cannot
link. Its non-virtual methods are defined here to look up those names, listed
in the same API table the MSVC bridge uses. On x64 `this` is the first
argument. Virtual calls need no help: the interfaces have one vtable, no
overloads, and declare their destructor last.
"""

import csv
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from backends.fmod_plan import VIRTUAL, signatures


def generate(sdk, output):
    api = ROOT / "evidence" / "amd64-api.csv"
    methods = signatures(sdk, api)
    with api.open(newline="", encoding="utf-8-sig") as f:
        rows = {}
        for r in csv.DictReader(f):
            if r["family"] == "FMOD" and r["amd64_symbol"].startswith("?"):
                name, cls = r["amd64_symbol"][1:].split("@")[:2]
                dll = r["original_dll"].lower().replace(".dll", "64.dll")
                rows[cls, name] = dll, r["amd64_symbol"]
    lines = [
        "#include <fmod_event.hpp>",
        "// Declared by hand: <windows.h> in this build brings the engine's prefix.",
        'extern "C" __declspec(dllimport) void *__stdcall LoadLibraryA(const char *);',
        'extern "C" __declspec(dllimport) void *__stdcall GetProcAddress(void *, const char *);',
        "namespace {",
        "void *lookup(const char *dll, const char *symbol)",
        "{",
        "    void *library = LoadLibraryA(dll);",
        "    return library ? GetProcAddress(library, symbol) : nullptr;",
        "}",
        "}",
        "namespace FMOD {",
    ]
    for (cls, name), args in sorted(methods.items()):
        if cls in VIRTUAL or (cls, name) not in rows:
            continue
        dll, symbol = rows[cls, name]
        params = ", ".join(f"{t} {n}" for t, n in args)
        types = ", ".join([f"{cls} *", *(t for t, _ in args)])
        values = ", ".join(["this", *(n for _, n in args)])
        lines += [
            f"FMOD_RESULT F_API {cls}::{name}({params})",
            "{",
            f"    using Function = FMOD_RESULT(F_API *)({types});",
            f'    static const auto function = reinterpret_cast<Function>(lookup("{dll}", "{symbol}"));',
            f"    return function ? function({values}) : FMOD_ERR_PLUGIN_MISSING;",
            "}",
        ]
    lines.append("}")
    output.write_text("\n".join(lines) + "\n", encoding="utf-8")


if __name__ == "__main__":
    generate(Path(sys.argv[1]), Path(sys.argv[2]))
