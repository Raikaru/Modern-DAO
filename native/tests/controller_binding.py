"""Compare two successful dao_game --physics-binding-check logs, including stderr.

Run each test from a build with DAO_PHYSICS_BINDING_TEST=ON. Pass the reference
log first. The fixtures use the same campaign capsule, gravity and masks. Each
row gives the requested center and X displacement followed by the observed
center, final flags, ceiling retry and three callback indicators.
"""
import argparse
from math import dist, isfinite
from pathlib import Path


CASES = """stationary glancing excluded_mask disabled_actor approach approaching
advance opposing filtered_in filtered_out second_blocker released
crate moving_crate ignored_crate lift lift_raised lift_removed
first_step second_step too_high down_steps low_lintel uphill downhill
steep_short steep steep_long steep_down""".split()


def read_log(path, provider):
    lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    if [s for s in lines if s.startswith("binding provider ")] != ["binding provider " + provider]:
        raise ValueError(f"Expected a single {provider} launch")
    if lines.count("Campaign physics binding check passed") != 1:
        raise ValueError(f"{provider} did not finish the binding checks")
    records = {}
    for line in lines:
        if not line.startswith("binding walk "):
            continue
        fields = line.split()
        if len(fields) != 15 or fields[2] in records:
            raise ValueError(f"{provider} malformed or duplicate movement record")
        name = fields[2]
        xyz = tuple(map(float, fields[3:10]))
        flags, *events = map(int, fields[10:])
        if not all(map(isfinite, xyz)) or not 0 <= flags <= 7 or not all(e in (0, 1) for e in events):
            raise ValueError(f"{provider} invalid result for {name}")
        records[name] = xyz[:4], xyz[4:], (flags, *events)
    if list(records) != CASES:
        raise ValueError(f"{provider} missing, extra or reordered walks")
    return records


def compare(reference, candidate):
    a, b = read_log(reference, "PHYSX"), read_log(candidate, "BOX3D")
    errors = {}
    for name in CASES:
        start_a, end_a, events_a = a[name]
        start_b, end_b, events_b = b[name]
        if start_a != start_b:
            raise ValueError(f"Input changed for {name}")
        if events_a != events_b:
            raise ValueError(f"Collision flags, retry or callbacks changed for {name}")
        errors[name] = dist(end_a, end_b)
    worst = max(errors, key=errors.get)
    print(f"{len(errors)} matching walk inputs, flags, retries and callback types. "
          f"Largest endpoint distance {errors[worst]:.9g} at {worst}.")
    if errors[worst] > .001:
        raise ValueError("Endpoint distance exceeds 0.001 game units")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("physx", type=Path)
    parser.add_argument("box3d", type=Path)
    args = parser.parse_args()
    try:
        compare(args.physx, args.box3d)
    except (OSError, ValueError) as error:
        parser.error(str(error))
