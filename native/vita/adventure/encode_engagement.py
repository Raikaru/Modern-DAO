"""Convert a local, numeric test recording to C++ data for an offline QA build."""
import argparse
from pathlib import Path
import re
import zlib


def encode(raw):
    if len(raw) > 23000 or not raw.endswith(b"\n"):
        raise ValueError("truncated or oversized engagement")
    lines = raw.split(b"\n")[:-1]
    match = re.fullmatch(rb"DAO-ENGAGEMENT-1 (0|[1-9][0-9]?)", lines[0])
    if not match or int(match[1]) >= 64 or len(lines) > 1801:
        raise ValueError("invalid target row or duration")
    row = int(match[1])
    result = [
        "// Generated analog input. Only bounded decimal fields are accepted.",
        "#pragma once",
        "#include <array>",
        "namespace dao::vita::adventure::engagement {",
        f"inline constexpr unsigned choice={row}, checksum={zlib.crc32(raw)}u;",
        f"inline constexpr std::array<Stick,{len(lines)-1}> approach={{{{",
    ]
    for line in lines[1:]:
        if not re.fullmatch(rb"(?:0|-?[1-9][0-9]{0,3}) (?:0|-?[1-9][0-9]{0,3})", line):
            raise ValueError("invalid stick record")
        right, forward = map(int, line.split())
        if max(abs(right), abs(forward)) > 1000:
            raise ValueError("stick outside controller range")
        result.append(f"    {{{right},{forward}}},")
    result += ["}};", "}"]
    return "\n".join(result)+"\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording", type=Path)
    parser.add_argument("header", type=Path)
    args = parser.parse_args()
    with args.recording.open("rb") as stream:
        header = encode(stream.read(23001))
    args.header.write_text(header, encoding="ascii")
