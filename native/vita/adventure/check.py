#!/usr/bin/env python3
"""Check a campaign round trip after trail-results has verified its job."""
import argparse
import csv
from pathlib import Path
import re
import sys

COLUMNS = "run_id platform release sequence kind code value status".split()
PHASE = {1: "data", 2: "session", 3: "initial scene", 4: "pause",
         5: "first link", 10: "outbound movement", 11: "outbound arrival",
         15: "return link", 20: "return movement", 21: "return arrival"}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def fields(version=1):
    def group(label, *codes):
        return [(label, code) for code in codes]

    def sample(base):
        return group("memory", *range(base, base+9)) + group("clock", *range(base, base+6))

    require(version in (1, 2), "unsupported check format")
    result = group("world", 4) if version == 2 else []
    result += sample(0) + group("world", 3) + group("party", 1) + group("timing", 0, 3) + sample(10)
    if version == 2:
        result += group("party", 2, 3, 4, 5)
    result += group("party", 0)
    for base in (0, 10):
        result += group("motion", *range(base, base+4))
        result += group("timing", base+1) + group("dialog", base+3)
        result += group("render", *range(base, base+(9 if version == 2 else 4)))
        result += group("timing", base+2) + group("world", base+1)
        result += sample(base+20)
    return result + group("world", 0, 2) + group("script", *range(8)) + group("dialog", 0, 1, 2) + group("render", 30)


def read(path, plans, source):
    match = re.fullmatch(r"(?:qa|area)-result-([a-f0-9]{32})-campaign-check\.csv", path.name)
    require(match and match[1] != "0"*32, "bad check filename")
    run = match[1]
    plan = plans/f"area-request-{run}-campaign-check.txt"
    require(not plan.is_symlink() and plan.is_file() and plan.stat().st_size < 128, "missing plan")
    req = re.fullmatch(rb"DAOV1 "+run.encode()+rb" campaign-check ([0-9a-f]{32})\n", plan.read_bytes())
    require(req and req[1] != b"0"*32, "bad release or run ID")
    expected = [run, "vita" if source in ("vita", "vita-emulator") else "host", req[1].decode()]
    require(not path.is_symlink() and path.is_file() and 0 < path.stat().st_size <= 65536, "bad check size")
    with path.open(encoding="ascii", newline="") as stream:
        data = csv.reader(stream, strict=True)
        require(next(data, []) == COLUMNS, "unknown check schema")
        rows = list(data)
    extended = bool(rows) and rows[0][4:6] == ["world", "4"]
    schema = fields(2 if extended else 1)
    result = {}
    for seq, row in enumerate(rows):
        require(len(row) == len(COLUMNS) and row[:3] == expected and row[3] == str(seq),
                f"wrong identity or sequence at row {seq}")
        kind, code, raw, status = row[4:]
        require(re.fullmatch(r"0|[1-9]\d?", code) and re.fullmatch(r"-1|0|[1-9]\d{0,18}", raw),
                "invalid counter encoding")
        index, value = int(code), int(raw)
        if kind == "error" and status == "FAIL":
            raise ValueError("campaign stopped during " + PHASE.get(index, "unknown phase"))
        require(seq < len(schema) and (kind, index) == schema[seq], f"unexpected measurement at row {seq}")
        require(status == "PASS", f"failed {kind} counter {index}")
        require((value >= 0 or kind in ("clock", "memory")) and value < 2**63, "out of range")
        result[kind, index] = value
    require(len(result) == len(schema), "incomplete trip")
    if extended:
        require(result["world", 4] == 2, "unsupported check version")
        require(result["party", 2] > 0 and result["party", 3] == 1, "menu was unavailable")
        categories = result["party", 4]
        require((categories == 0 or 3 <= categories <= 64) and result["party", 5] <= categories,
                "invalid inventory traversal")
    require(result["party", 0] == 1 and result["world", 3] in (0, 1), "bad pause or snapshot flag")
    require(result["world", 0] == 2 and result["world", 2] == 0, "wrong transition count")
    require(result["script", 0] and result["script", 7] >= 2, "missing script dispatch")
    require(not (result["script", 4] or result["script", 5] or result["render", 30]), "runtime errors")
    for offset in (0, 10):
        if extended:
            size, meshes, eligible, hits, misses = (result["render", offset+k] for k in range(4, 9))
            require(meshes <= eligible and bool(size) == bool(meshes) and
                    (not hits or meshes) and (not misses or meshes < eligible), "invalid walk cache")
        require(0 < result["motion", offset] <= 480 and result["motion", offset+1] > 0 and
                result["motion", offset+3] == 1 and result["world", offset+1] == 1 and
                result["render", offset] > 0, "no traversed link or player draw")
    for offset in (0, 10, 20, 30):
        for k in range(offset, offset+4):
            mhz = result["clock", k]
            require(mhz == -1 or 0 < mhz < 2000, "invalid frequency")
        free, largest = result["memory", offset+1], result["memory", offset+3]
        require(largest == -1 or 0 <= largest <= free, "invalid heap sample")
    return result


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--source", choices=("vita", "vita-emulator", "desktop", "arm-qemu"), required=True)
    ap.add_argument("--requests", type=Path, required=True, help="plans reconstructed by trail-results")
    ap.add_argument("file", type=Path)
    args = ap.parse_args()
    try:
        r = read(args.file, args.requests, args.source)
    except (OSError, ValueError, csv.Error) as ex:
        sys.exit(f"Cannot validate campaign check. {ex}")
    print(args.source, "party", r["party", 1], "initial load ms", (r["timing", 0]+r["timing", 3])/1000)
    for name, base in (("outbound", 0), ("return", 10)):
        if ("world", 4) in r:
            print(name, "walk cache bytes", r["render", base+4],
                  "hits", r["render", base+7], "misses", r["render", base+8])
        print(name, "inputs", r["motion", base], "distance m", r["motion", base+1]/1000,
              "load ms", r["timing", base+2]/1000)
    print("arrivals", r["world", 0], "script instructions", r["script", 0],
          "random words", r["script", 1], "conversations", r["dialog", 0])
    print("maximum sampled heap bytes", max(r["memory", i] for i in (0, 10, 20, 30)))


if __name__ == "__main__":
    main()
