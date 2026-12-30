#!/usr/bin/env python3
"""Check a campaign start, round trip or combat recording after trail-results verifies its job."""
import argparse
import csv
from pathlib import Path
import re
import sys

COLUMNS = "run_id platform release sequence kind code value status".split()
PHASE = {1: "data", 2: "session", 3: "initial scene", 4: "pause",
         5: "first link", 10: "outbound movement", 11: "outbound arrival",
         15: "return link", 20: "return movement", 21: "return arrival",
         31: "encounter approach", 32: "target selection", 33: "combat",
         41: "character creation", 42: "character confirmation", 43: "new game arrival",
         44: "first frame", 45: "opening inputs", 46: "opening conversation",
         47: "return to exploration", 48: "local save", 49: "load and replay",
         50: "movement after load", 51: "origin traversal", 52: "origin arrival",
         53: "party reload", 54: "autosave reload"}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def fields(version=1):
    def group(label, *codes):
        return [(label, code) for code in codes]

    def sample(base):
        return group("memory", *range(base, base+9)) + group("clock", *range(base, base+6))

    require(1 <= version <= 12, "unsupported check format")
    result = group("world", 4) if version >= 2 else []
    result += sample(0) + group("world", 3) + group("party", 1) + group("timing", 0, 3) + sample(10)
    if version in (10, 12):
        return (result + group("motion", 40, 50, 52, 53) + group("world", 12, 13)
                + (group("motion", 62, 63) if version == 12 else [])
                + group("party", 16) + group("world", 11) + group("script", 4, 5, 12, 39)
                + group("dialog", 0) + group("render", 30, 35) + sample(20)
                + group("dialog", 7) + group("motion", 54) + group("script", 41) + sample(30))
    if version >= 4:
        result += (group("party", *range(6, 15)) + group("world", 5, 6, 7)
                   + group("script", *range(30, 35)) + group("render", 31, 32, 33))
        if version >= 7:
            journey = (result + group("timing", 6) + group("motion", 40, 50, 51, 55, 56)
                    + (group("world", 14, 15) + group("motion", *range(59, 64))
                       + group("script", 65, 66) if version == 11 else [])
                    + group("party", *range(15, 21)) + group("world", 0, 1, 2)
                    + group("script", *range(7), 12, *range(35, 41), *range(42, 46))
                    + (group("script", *range(46, 65)) if version >= 8 else [])
                    + group("dialog", 0, 1, 2, 6) + group("render", 30) + sample(20)
                    + group("timing", 7) + group("world", 8) + group("motion", 52, 53))
            if version in (9, 11):
                return journey + group("world", 10, 13) + group("motion", 57, 58) + sample(30)
            return (journey
                    + group("timing", 8) + group("world", 9) + group("render", 35)
                    + group("world", 10) + group("timing", 9) + group("world", 11)
                    + group("motion", 54) + group("script", 41) + group("render", 34) + sample(30))
        resume = (group("timing", 7) + group("world", 8) + group("motion", 52, 53)
                  + group("timing", 8) + group("world", 9) + group("motion", 54)
                  + group("script", 41) + group("render", 34) + sample(30)) if version >= 6 else []
        story = (group("dialog", 3, 4, 5, 6) + group("party", 15)
                 + group("script", *range(35, 41))) if version >= 5 else []
        return (result + story
                + group("timing", 6) + group("motion", 50, 51) + group("script", *range(7))
                + group("dialog", 0, 1, 2) + group("render", 30) + sample(20) + resume)
    if version == 3:
        return (result + group("timing", 4) + group("motion", 40, 41, 42, 43)
                + group("timing", 5) + group("motion", 44)
                + group("script", *range(6), *range(8, 29)) + group("render", 30) + sample(20))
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


def _report(path, plans, source):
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
    if extended:
        require(rows[0][6:7] in ([str(n)] for n in range(2, 13)), "unsupported check version")
    version = int(rows[0][6]) if extended else 1
    schema = fields(version)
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
    require(len(result) == len(schema), "incomplete campaign check")
    require(result["world", 3] in (0, 1), "bad snapshot flag")
    require(not (result["script", 4] or result["script", 5] or result["render", 30]), "runtime errors")
    for offset in ((0, 10, 20) if 3 <= version < 6 else (0, 10, 20, 30)):
        for k in range(offset, offset+4):
            mhz = result["clock", k]
            require(mhz == -1 or 0 < mhz < 2000, "invalid frequency")
        free, largest = result["memory", offset+1], result["memory", offset+3]
        require(largest == -1 or 0 <= largest <= free, "invalid heap sample")
    if version >= 4:
        require(result["world", 3] == result["party", 1] == 0, "unexpected saved party")
        if version in (10, 12):
            if version == 12:
                require(0 < result["motion", 63] <= result["motion", 50] and
                        result["motion", 62] + result["motion", 63] == result["motion", 50],
                        "invalid number of steps restored from area")
            require(result["world", 12] in (0, 1) and result["world", 13] < 2**32 and
                    result["motion", 40] < 2**32 and 0 < result["motion", 50] < result["motion", 52]
                    and 0 < result["motion", 53] <= 4 << 20, "invalid cold-load journal")
            require(1 <= result["party", 16] <= 4 and result["world", 11] == 1
                    and result["render", 35] > 0 and result["dialog", 0] > 0 and
                    not any(result["script", n] for n in (12, 39, 41)), "invalid restored party")
            require((result["dialog", 7] == 1 and result["motion", 54] == 0)
                    or (result["dialog", 7] == 0 and result["motion", 54] > 0), "resume failed")
            return expected, result
        require(result["party", 6] == 1 and result["party", 7] in (1, 2) and result["party", 8] in (1, 3),
                "invalid Dalish hero")
        require(all(result["party", i] > 0 for i in range(9, 15)) and result["party", 13] <= 128,
                "missing character data or input")
        require(result["world", 5] == 1 and result["world", 6] > 0 and result["world", 7] <= 500,
                "unexpected area or arrival point")
        require(result["script", 30] >= 4 and 0 < result["script", 31] <= result["script", 0]
                and result["script", 33] == result["script", 34] == 1, "missing campaign startup")
        require(result["render", 31] > 0 and result["render", 32] > 0, "missing character draw")
        if version >= 7:
            continued = version == 11 and result["motion", 60] > 0
            if version == 11:
                require(result["world", 15] < 2**32 and result["world", 14] < 2**32 and
                        result["motion", 59] < 2**32 and 0 < result["motion", 63] <= result["motion", 50],
                        "invalid area image or previous recording")
                if continued:
                    require(result["motion", 60] < result["motion", 50] and
                            result["motion", 60] < result["motion", 61] < result["motion", 52] and
                            result["motion", 62] <= result["motion", 60], "inconsistent prior journey")
                else:
                    require(not result["world", 14] and not any(result["motion", k] for k in (59, 61, 62)),
                            "start unexpectedly cites a prior journey")
            require(result["motion", 40] < 2**32 and result["motion", 50] > 0 and
                    0 < result["motion", 55] <= 60000-result["motion", 50] and
                    result["motion", 51] > 0 and (continued or result["motion", 56] > 0), "missing travel inputs")
            if version == 11 and result["party", 16] == 1:
                require(result["party", 17] == 1 and result["party", 15] and result["script", 65] and
                        not any(result["party", n] for n in range(18, 21)), "incomplete party departure")
            else:
                require(result["party", 15] > result["party", 10] and
                        2 <= result["party", 16] == result["party", 17] <= 4 and
                        all(result["party", n] for n in range(18, 21)), "incomplete recruitment")
            require((version == 8 or result["world", 0] > 0) and result["world", 1] == 1 and not result["world", 2]
                    and result["script", 2] > 0 and result["script", 3] > 0 and
                    result["script", 6] > 0, "missing area transition")
            require(not result["script", 12] and not result["script", 39] and all(
                result["script", n] > 0 for n in (35, 36, 37, 38, 40, 42, 43, 44)),
                "incomplete origin events")
            require(result["dialog", 0] >= (1 if version == 8 else 2) and result["dialog", 1] > result["dialog", 6]
                    and 0 < result["dialog", 2] <= result["motion", 55], "missing dialogue")
            if version >= 8:
                require(all(result["script", n] > 0 for n in (46, 47, 50, 52, 53, 55, 56, 58, 64))
                        and result["script", 51] <= result["script", 53]
                        and result["script", 52] <= result["motion", 55]
                        and not result["script", 62] and not result["script", 63],
                        "missing battle, experience or return to exploration")
            if version in (9, 11):
                require(result["world", 8] == result["world", 10] == 1 and result["world", 13] < 2**32
                        and 0 < result["motion", 57] < result["motion", 50] < result["motion", 52]
                        and result["motion", 57] < result["motion", 58] < result["motion", 52]
                        and 0 < result["motion", 53] <= 4 << 20, "invalid split save")
                return expected, result
            require(result["world", 10] == result["world", 11] == 1 and result["render", 35] > 0,
                    "incomplete party or autosave load")
        else:
            require(result["motion", 50] <= 90 and (result["motion", 51] > 0 or result["dialog", 0] > 0),
                    "no movement or opening dialogue")
        if 5 <= version <= 6:
            require(all(result["script", n] == 1 for n in range(35, 39)) and
                    not result["script", 39] and result["script", 40] > 0, "incomplete event delivery")
            require(result["dialog", 0] == 1 and result["dialog", 1] > result["dialog", 6] and
                    result["dialog", 2] == result["dialog", 4] > 0 and
                    result["dialog", 4]+result["dialog", 5] == result["dialog", 3] <= 128,
                    "incomplete opening replies")
            require(result["party", 15] > result["party", 10] and result["script", 6] > 0,
                    "missing story item or plot change")
            require(result["motion", 50] == 15 and result["motion", 51] > 0 and
                    result["script", 2] > 0, "missing post-dialogue input")
        if version >= 6:
            require(result["world", 8] == result["world", 9] == 1 and
                    result["motion", 52] > result["motion", 50] and
                    0 < result["motion", 53] <= 4 << 20, "invalid local checkpoint")
            require(result["motion", 54] > 0 and not result["script", 41] and not result["render", 34],
                    "resume failed")
        return expected, result
    if version == 3:
        require(result["motion", 40] < 2**32 and result["motion", 41] <= 1800 and
                result["motion", 42] < 64 and result["motion", 44] == 900, "invalid recording")
        require(result["script", 8] == 1 and not result["script", 12], "bad attack order")
        require(all(result["script", i] > 0 for i in (0, 9, 19, 20, 22, 23, 24)) and
                result["script", 16] > result["script", 23], "incomplete two-sided combat")
        return expected, result
    if extended:
        require(result["party", 2] > 0 and result["party", 3] == 1, "menu was unavailable")
        categories = result["party", 4]
        require((categories == 0 or 3 <= categories <= 64) and result["party", 5] <= categories,
                "invalid inventory traversal")
    require(result["party", 0] == 1, "bad pause flag")
    require(result["world", 0] == 2 and result["world", 2] == 0, "wrong transition count")
    require(result["script", 0] and result["script", 7] >= 2, "missing script dispatch")
    for offset in (0, 10):
        if extended:
            size, meshes, eligible, hits, misses = (result["render", offset+k] for k in range(4, 9))
            require(meshes <= eligible and bool(size) == bool(meshes) and
                    (not hits or meshes) and (not misses or meshes < eligible), "invalid walk cache")
        require(0 < result["motion", offset] <= 480 and result["motion", offset+1] > 0 and
                result["motion", offset+3] == 1 and result["world", offset+1] == 1 and
                result["render", offset] > 0, "no traversed link or player draw")
    return expected, result


def read(path, plans, source):
    return _report(path, plans, source)[1]


def read_pair(saved, saved_plans, restored, restored_plans, source, verify):
    first, before = _report(saved, saved_plans, source)
    second, after = _report(restored, restored_plans, source)
    require(first[0] != second[0], "expected independent launches")
    require(first[1:] == second[1:], "different platform or campaign release")
    verify(before, after)
    return after


def read_cold_pair(saved, saved_plans, restored, restored_plans, source):
    return read_pair(saved, saved_plans, restored, restored_plans, source, verify_cold_pair)


def verify_stage_pair(before, after):
    """Link the next input segment to the exact previous manual save."""
    require(before["world", 4] in (9, 11) and after["world", 4] == 11 and
            after["motion", 60] > 0, "expected staged continuation")
    require(before["world", 13] == after["world", 14], "previous game state differs")
    for a, b in ((40, 59), (50, 60), (52, 61)):
        require(before["motion", a] == after["motion", b], "previous recording differs")
    if before["world", 4] == 11 and after["motion", 62] != after["motion", 60]:
        require(before["motion", 63] + after["motion", 62] == before["motion", 50],
                "area replay length differs")


def verify_cold_pair(saved, restored):
    """Compare validated reports from the same release and test station."""
    require(saved["world", 4] in (9, 11) and restored["world", 4] in (10, 12), "expected split save and cold restore")
    require(saved["motion", 40] == restored["motion", 40], "different controller recording")
    manual = restored["world", 12] == 1
    for before, after in ((50, 50), (52, 52)) if manual else ((57, 50), (58, 52)):
        require(saved["motion", before] == restored["motion", after], "different journal length")
    if manual:
        if saved["world", 4] == 11 and restored["world", 4] == 12:
            require(saved["motion", 63] == restored["motion", 63], "manual area image changed")
        require(saved["world", 13] == restored["world", 13] and
                saved["party", 16] == restored["party", 16] and
                saved["motion", 53] == restored["motion", 53], "manual state changed after restart")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--source", choices=("vita", "vita-emulator", "desktop", "arm-qemu"), required=True)
    ap.add_argument("--requests", type=Path, required=True, help="plans reconstructed by trail-results")
    ap.add_argument("--saved", type=Path, help="earlier split campaign save report")
    ap.add_argument("--saved-requests", type=Path, help="request plans for the earlier save report")
    ap.add_argument("--continuation", action="store_true", help="link a new stage to the previous save")
    ap.add_argument("file", type=Path)
    args = ap.parse_args()
    try:
        if bool(args.saved) != bool(args.saved_requests):
            ap.error("supply --saved and --saved-requests together")
        if args.continuation:
            if not args.saved:
                ap.error("--continuation requires --saved and --saved-requests")
            r = read_pair(args.saved, args.saved_requests, args.file, args.requests, args.source, verify_stage_pair)
            print("Verified previous state and recorded input prefix")
        elif args.saved:
            r = read_cold_pair(args.saved, args.saved_requests, args.file, args.requests, args.source)
            print("Verified save and cold restore pair")
        else:
            r = read(args.file, args.requests, args.source)
    except (OSError, ValueError, csv.Error) as ex:
        sys.exit(f"Cannot validate campaign check. {ex}")
    if r.get(("world", 4)) in (10, 12):
        if r["world", 4] == 12:
            print("restored steps", r["motion", 63], "replayed steps", r["motion", 62])
        print(args.source, "manual" if r["world", 12] else "autosave", "cold restore ms", r["timing", 3]/1000,
              "party", r["party", 16], "events", r["motion", 52], "digest", r["world", 13],
              "paused", r["dialog", 7], "walk m", r["motion", 54]/1000)
        return
    print(args.source, "party", r["party", 1], "initial load ms", (r["timing", 0]+r["timing", 3])/1000)
    if r.get(("world", 4), 0) >= 4:
        print("new game", {1: "male", 2: "female"}[r["party", 7]],
              {1: "warrior", 3: "rogue"}[r["party", 8]], "abilities", r["party", 9],
              "items", r["party", 10], "quickslots", r["party", 11], "stat records", r["party", 12])
        print("inputs", r["party", 13], "screens", r["party", 14], "actors", r["world", 6],
              "spawn error mm", r["world", 7], "preview draws", r["render", 31],
              "player draws", r["render", 32])
        print("module events", r["script", 30], "opening instructions", r["script", 31],
              "cutscenes skipped", r["script", 32], "total instructions", r["script", 0],
              "distance m", r["motion", 51]/1000, "conversations", r["dialog", 0])
        if r["world", 4] >= 5:
            print("turns", r["dialog", 1], "silent cuts", r["dialog", 6], "replies", r["dialog", 2],
                  "items after", r["party", 15], "plot changes", r["script", 6],
                  "area resumed", r["script", 38], "undelivered", r["script", 39])
        if r["world", 4] >= 7:
            print("controller CRC32", r["motion", 40], "ticks", r["motion", 50],
                  "buttons", r["motion", 55], "party", r["party", 16], "recruits", r["script", 42],
                  "follower steps", r["motion", 56], "heartbeat events", r["script", 43])
            print("arrivals", r["world", 0], "companion gear", r["party", 18], "abilities",
                  r["party", 19], "quickslots", r["party", 20])
            if ("timing", 9) in r:
                print("autosave reload ms", r["timing", 9]/1000)
        if r["world", 4] >= 8:
            print("player orders", r["script", 52], "enemy attacks", r["script", 50],
                  "enemy impact events", r["script", 51], "hostile deaths", r["script", 56],
                  "party deaths", r["script", 57], "experience gained", r["script", 58],
                  "weapon changes", r["script", 61])
        if r["world", 4] == 11:
            print("previous ticks", r["motion", 60], "cached ticks", r["motion", 63],
                  "departures", r["script", 65], "motion fallbacks", r["script", 66])
        if r["world", 4] in (9, 11):
            print("manual events", r["motion", 52], "autosave events", r["motion", 58],
                  "save ms", r["timing", 7]/1000, "digest", r["world", 13], "restores requested separately")
            return
        if r["world", 4] >= 6:
            print("saved inputs", r["motion", 52], "journal bytes", r["motion", 53],
                  "save ms", r["timing", 7]/1000, "reload ms", r["timing", 8]/1000,
                  "matched", r["world", 9], "walk after load m", r["motion", 54]/1000)
        return
    if r.get(("world", 4)) == 3:
        print("fixture crc32", r["motion", 40], "inputs", r["motion", 41], "target row", r["motion", 42],
              "distance m", r["motion", 43]/1000, "combat ticks", r["motion", 44])
        print("NPC moves", r["script", 24], "attacks", r["script", 22], "impacts", r["script", 23],
              "other impacts", r["script", 16] - r["script", 23], "health drops", r["script", 19],
              "aggregate HP lost", r["script", 20]/1000)
        print("instructions", r["script", 0], "random words", r["script", 1],
              "actor events", r["script", 9], "deferred orders", r["script", 12])
        return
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
