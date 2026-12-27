"""Launch the modern Microsoft compiler and linker."""

import os
from pathlib import Path

BUILD = Path(os.environ["P"])
SDK = Path(os.environ["SDK"])
VC = Path(os.environ["MSVC_BIN"])
SOURCE = Path(os.environ["SRC"])
NATIVE = os.name == "nt"
ARCH = os.environ.get("DAO_BUILD_ARCH", "x86")
if ARCH not in ("x86", "x64"):
    raise ValueError("Expected x86 or x64")
X64 = ARCH == "x64"
CODEGEN = ["/std:c++17", "/DNX64"] if X64 else ["/arch:IA32", "/std:c++14"]


def target_flags(flags):
    return [f for f in flags if not (X64 and f == "/Oy")]


def as_include(path):
    """Return a spelling usable in a #include directive."""
    return ("" if NATIVE else "Z:") + path.as_posix()


def tool_command(program):
    binary = str(VC / (program + ".exe"))
    return [binary] if NATIVE else ["wine", binary]


def includes():
    # The old DirectX SDK includes rpcsal.h. Append that SDK to INCLUDE
    # after the Windows SDK so its old RPC annotations cannot take precedence.
    return [
        (BUILD if X64 else SDK) / "nxh",
        (BUILD if X64 else SDK) / "nxu",
        SDK / "fmod",
        SDK / "tinyxml",
        SDK / "zlib-1.2.3",
        SDK / "jpeg-6b",
        BUILD / "jconfig",
        SDK / "expat-1.95.7/lib",
        SDK / "eastl",
    ]
