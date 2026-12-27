"""Map the AMD64 link failure to the original import libraries, one symbol at a time.

A matching exported name is necessary but cannot prove the layouts, calling
conventions or on-disk asset versions used by the library.
"""

import argparse
from collections import Counter
import csv
from pathlib import Path
import re

from audit_middleware import inspect, FAMILIES


def target(symbol):
    if symbol.startswith('"'):
        symbol = symbol[symbol.rindex("(") + 1 : -1]
    return symbol.removeprefix("__imp_")


def stem(symbol):
    name = target(symbol)
    if name.startswith("?"):
        return name.split("@@", 1)[0]
    return re.sub(r"@\d+$", "", name.lstrip("_"))


def rows(path):
    with path.open(encoding="utf8", newline="") as f:
        yield from csv.DictReader(f)


def map_symbols(x86, amd64, output):
    vendor = {}
    for r in rows(x86):
        if r["dll"] not in FAMILIES:
            continue
        key = stem(r["symbol"])
        if key in vendor:
            raise ValueError("Ambiguous x86 overload " + key)
        vendor[key] = r
    result = []
    for r in rows(amd64):
        k = stem(r["symbol"])
        if k not in vendor:
            raise ValueError("No unique x86 import for " + k)
        orig = vendor.pop(k)
        if FAMILIES[orig["dll"]] != r["group"]:
            raise ValueError("Unexpected owner for " + k)
        result.append(
            (
                r["group"],
                orig["dll"],
                target(r["symbol"]),
                orig["symbol"],
                r["example_object"],
            )
        )
    if vendor:
        raise ValueError(
            f"Expected to account for all x86 imports. {len(vendor)} remain."
        )
    with output.open("w", newline="", encoding="utf8") as f:
        w = csv.writer(f)
        w.writerow(
            ["family", "original_dll", "amd64_symbol", "x86_import", "example_object"]
        )
        w.writerows(sorted(result))
    print("Unique API names matched", len(result))
    for name, count in sorted(Counter(i[1] for i in result).items()):
        print(name, count)


def check_candidate(required, path):
    image = inspect(path)
    if image["arch"] != "AMD64":
        raise SystemExit(f"{path.name} is {image['arch']}. AMD64 required.")
    missing = sorted(set(required) - image["exports"])
    print(
        f"{path.name} has {len(required)-len(missing)} of {len(required)} required named exports"
    )
    for name in missing:
        print("Missing", name)
    if missing:
        raise SystemExit(1)
    print("Verify the SDK ABI and run a feature test before enabling the library.")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument(
        "--api", type=Path, required=True, help="x86-api.csv from audit_middleware.py"
    )
    p.add_argument(
        "--link",
        type=Path,
        required=True,
        help="unresolved.csv from the initial AMD64 link",
    )
    p.add_argument("--out", type=Path, required=True)
    p.add_argument("--check", nargs=2, metavar=("ORIGINAL_DLL", "CANDIDATE_PATH"))
    args = p.parse_args()
    map_symbols(args.api, args.link, args.out)
    if args.check:
        dll, path = args.check
        dll = dll.lower()
        if dll == "d3dx9_36.dll":
            required = [r["symbol"] for r in rows(args.api) if r["dll"] == dll]
        else:
            required = [
                r["amd64_symbol"] for r in rows(args.out) if r["original_dll"] == dll
            ]
        if not required:
            p.error("Unknown original DLL. Specify a name in the coverage table.")
        check_candidate(required, Path(path))


if __name__ == "__main__":
    main()
