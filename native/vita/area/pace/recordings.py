"""Prepare bounded DAO Trail requests in a new local directory. No network access."""
import argparse
from pathlib import Path
import secrets
import sys
from typing import NamedTuple
import zlib

AREAS = ("forest", "ruins", "denerim")
FIXED = ("physics", "render", "shot", "walk", "pace")
BUILDS = ("1.01", "1.02", "1.03")


class Settings(NamedTuple):
    width: int
    pool: int
    kernel: int
    cadence: int
    limit: int
    ticks: int


def parse_plan(data):
    """Parse the exact bytes also used by the Go helper and Vita Trial."""
    def number(token):
        n = int(token)
        if str(n).encode("ascii") != token:
            raise ValueError("noncanonical input number")
        return n

    args = data.split(b" ")
    if len(data) > 1400 or not 6 <= len(args) <= 37:
        raise ValueError("need 1 to 32 input segments")
    width, pool, kernel, cadence, limit = map(number, args[:5])
    if width not in (480, 720, 960) or pool not in (0, 4, 8, 12, 16):
        raise ValueError("invalid width or texture pool")
    if kernel not in (0, 1) or cadence not in (0, 1) or not 0 <= limit <= 12:
        raise ValueError("invalid kernel, display mode or actor limit")
    ticks = 0
    for segment in args[5:]:
        values = list(map(number, segment.split(b",")))
        if len(values) != 6 or values[0] <= 0 or any(abs(n) > 1000 for n in values[1:]):
            raise ValueError("invalid duration or stick input")
        ticks += values[0]
    if ticks > 1800:
        raise ValueError("recording exceeds 1,800 ticks")
    return Settings(width, pool, kernel, cadence, limit, ticks)


def compile_batch(lines, build):
    """Return ordered (name, payload) pairs after validating the whole batch."""
    if build not in BUILDS:
        raise ValueError("unsupported version")
    batch = []
    for index, line in enumerate(lines, 1):
        if not line or line.startswith("#"):
            continue
        if len(batch) == 32:
            raise ValueError("link limit is 32 requests")
        preset, space, numeric = line.partition(" ")
        area, _, kind = preset.partition("-")
        try:
            if preset != "status" and area not in AREAS:
                raise ValueError("unknown area")
            if kind in ("tour", "photo"):
                if build == "1.01":
                    raise ValueError("1.01 accepts fixed requests only")
                plan = parse_plan(numeric.encode("ascii"))
                if build == "1.03" and kind == "tour" and not plan.cadence and plan.ticks > 900:
                    raise ValueError("one-refresh tour exceeds 900 simulation ticks")
            elif (preset != "status" and kind not in FIXED) or space:
                raise ValueError("unknown or malformed preset")
        except ValueError as error:
            raise ValueError(f"line {index} {error}") from error
        # Sorting by filename preserves order when the entire batch is present.
        token = f"{len(batch):02x}" + secrets.token_hex(15)
        name = f"area-request-{token}-{preset}.txt"
        batch.append((name, f"DAOV1 {token} {line}\n".encode("ascii")))
    if not batch:
        raise ValueError("empty batch")
    return batch


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", choices=BUILDS, default="1.01")
    parser.add_argument("script", type=Path, help="one fixed preset or numeric recording per line")
    parser.add_argument("output", type=Path, help="new private staging directory")
    options = parser.parse_args()
    try:
        if options.script.stat().st_size > 65536:
            raise ValueError("batch file must fit in 64 KiB")
        batch = compile_batch(options.script.read_text(encoding="ascii").splitlines(), options.build)
        options.output.mkdir(mode=0o700)
        for i, (name, data) in enumerate(batch, 1):
            with (options.output/name).open("xb") as f:
                f.write(data)
            _, _, command = data[:-1].split(b" ", 2)
            preset, _, plan = command.partition(b" ")
            detail = f"    {parse_plan(plan).ticks} ticks    CRC {zlib.crc32(plan)}" if plan else ""
            print(f"{i:2d}    {preset.decode('ascii')}{detail}")
        print(len(batch), "local requests ready for", options.build)
    except (OSError, ValueError) as error:
        sys.exit(f"Cannot prepare batch. {error}")


if __name__ == "__main__":
    main()
