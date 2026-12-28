"""Compare the two AMD64 CPU solvers on identical private inputs."""
import csv
import json
import math
from pathlib import Path
import sys


def require(condition, message):
    if not condition:
        raise ValueError(message)


def compare(inputs, control, native):
    def rows(root, name):
        with (root / name).open(encoding='ascii', newline='') as f:
            return list(csv.DictReader(f))

    def pairs(name, count):
        left, right = rows(control, name), rows(native, name)
        require(len(left) == len(right) == count and count > 0, f'Unexpected record count for {name}')
        return zip(left, right)

    meta = json.loads((inputs / 'manifest.json').read_text(encoding='utf8'))
    meshes = len(meta['cooked'])
    cloths = sum(item['kind'] == 'CLTH' for item in meta['cooked'])
    for left, right in pairs('meshes.csv', meshes):
        require(left == right, 'Cooked mesh geometry or stream position mismatch')
    max_motion_difference = 0
    for left, right in pairs('cloth.csv', cloths):
        for key in ('id', 'vertices', 'indices', 'steps'):
            require(left[key] == right[key], f'Cloth mismatch for {key}')
        for row in (left, right):
            require(0 <= float(row['anchor_drift']) < 0.01 and 0 <= float(row['buffer_delta']) < 0.001,
                    'Unstable cloth anchor or output')
            require(math.isfinite(float(row['max_motion'])) and float(row['max_motion']) > 0,
                    'Invalid cloth displacement')
        delta = abs(float(left['max_motion']) - float(right['max_motion']))
        max_motion_difference = max(max_motion_difference, delta)

    distances = []
    hits = 0
    for sample in meta['areas']:
        file = Path(sample['file']).with_suffix('.csv').name
        for left, right in pairs(file, 1024):
            for key in ('x', 'y', 'z', 'hit', 'type'):
                require(float(left[key]) == float(right[key]), f'{file} differs in {key}')
            hits += int(right['hit'])
            delta = abs(float(left['distance']) - float(right['distance']))
            require(delta <= 0.001, f'{file} ray displacement {delta} exceeds 0.001 world units')
            distances.append(delta)
    require(distances and hits, 'Missing area or contact data')
    return dict(meshes=meshes, cloths=cloths, max_cloth_motion_delta=max_motion_difference,
                areas=len(meta['areas']), rays=len(distances), hits=hits,
                changed_distances=sum(d != 0 for d in distances), max_distance_delta=max(distances))


if __name__ == '__main__':
    print(json.dumps(compare(*map(Path, sys.argv[1:])), sort_keys=True))
