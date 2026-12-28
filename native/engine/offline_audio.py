"""Implement only the engine's direct, nonvirtual FMOD calls for silent mode.

EventSystem creation always fails in this configuration, so the engine never
receives an instance with virtual methods. Keep SDK-derived signatures in the
build folder, just as the Windows media bridge does.
"""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from backends.fmod_plan import VIRTUAL, signatures


def generate(sdk, output):
    api = ROOT / "evidence" / "amd64-api.csv"
    methods = signatures(sdk, api)
    lines = ["namespace FMOD {"]
    for (cls, name), args in sorted(methods.items()):
        if cls in VIRTUAL:
            continue
        params = ", ".join(t for t, _ in args)
        lines.append(f"FMOD_RESULT F_API {cls}::{name}({params}) {{ return FMOD_ERR_UNINITIALIZED; }}")
    lines.append("}")
    output.write_text("\n".join(lines) + "\n", encoding="utf-8")


if __name__ == "__main__":
    generate(Path(sys.argv[1]), Path(sys.argv[2]))
