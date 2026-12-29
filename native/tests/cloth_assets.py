"""Replay cloth nodes against their matching PHY support geometry, in memory."""

from pathlib import Path
import struct
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "probes"))
from game_data import Gff, NULL, archives, entries, require


def children(gff, node, key=6999):
    """MMHChildren and the generic MMHShapeTypeStruct use the same entries."""
    if key not in gff.records[node[0]][2]:
        return
    kind, address = gff.field(*node, key)
    if kind == 0xA000FFFF:
        offset = gff.word(address)
        if offset == NULL:
            return
        count, address = gff.word(offset), offset + 4
    else:
        require(kind == 0x2000FFFF, "Unexpected generic field")
        count = 1
    require(address + count * 8 <= len(gff.data), "Bad node list")
    for tag, at in struct.iter_unpack("<II", gff.data[address:address + 8 * count]):
        if at != NULL and tag >> 16 == 0x4000:
            yield tag & 0xffff, at


def values(gff, node, field, fmt):
    _, address = gff.field(*node, field)
    return struct.unpack_from("<" + fmt, gff.data, address)


def rotation(q):
    x, y, z, w = q
    # Matrix4x4f::FromQuaternionTranslation, expressed as three columns.
    return ((w*w+x*x-y*y-z*z, 2*(x*y+w*z), 2*(x*z-w*y)),
            (2*(x*y-w*z), w*w+y*y-x*x-z*z, 2*(y*z+w*x)),
            (2*(x*z+w*y), 2*(y*z-w*x), w*w+z*z-x*x-y*y))


def transform(pose, xyz, point=True):
    return tuple(sum(v * axis[i] for axis, v in zip(pose[:3], xyz)) +
                 (pose[3][i] if point else 0) for i in range(3))


def compose(parent, local):
    return tuple(transform(parent, v, i == 3) for i, v in enumerate(local))


def pack_pose(pose):
    return struct.pack("<12f", *(value for axis in pose for value in axis))


def hierarchy(gff):
    # Locate the node's MMH translation and rotation in its children. All
    # cloth and support transforms in the PC fixtures are rigid.
    zero = (0., 0., 0.)
    identity = (0., 0., 0., 1.)
    todo = [((0, 0), (*rotation(identity), zero))]
    seen = set()
    while todo:
        node, parent = todo.pop()
        require(node not in seen, "Repeated hierarchy node")
        seen.add(node)
        t, q = zero, identity
        descendants = list(children(gff, node))
        for child in descendants:
            tag = gff.records[child[0]][0]
            if tag == b"trsl":
                x, y, z, w = values(gff, child, 6047, "4f")
                t = (x / w, y / w, z / w) if w else (x, y, z)
            elif tag == b"rota":
                q = values(gff, child, 6048, "4f")
        pose = compose(parent, (*rotation(q), t))
        yield gff.records[node[0]][0], node, pose
        todo.extend((child, pose) for child in descendants)


def supports(gff):
    for tag, node, parent in hierarchy(gff):
        if tag != b"shap":
            continue
        axes = rotation(values(gff, node, 6060, "4f"))
        x, y, z, w = values(gff, node, 6061, "4f")
        center = (x / w, y / w, z / w) if w else (x, y, z)
        part, = children(gff, node, 6998)
        kind = gff.records[part[0]][0]
        extents, radius, height = (0., 0., 0.), 0., 0.
        if kind == b"caps":
            radius, = values(gff, part, 6072, "f")
            height, = values(gff, part, 6073, "f")
            # PHYToBlueprintBuilder offsets the local center from the base
            # and rotates the Y-axis cylinder by -pi/2 about X.
            center = transform((*axes, center), (0, 0, .5 * height + radius))
            axes = (axes[0], tuple(-x for x in axes[2]), axes[1])
        elif kind == b"boxs":
            extents = values(gff, part, 6071, "3f")
        else:
            require(kind == b"sphs", "Unexpected cloth support type")
            radius, = values(gff, part, 6072, "f")
        yield (struct.pack("<I", {b"sphs": 1, b"boxs": 2, b"caps": 3}[kind]) +
               pack_pose(compose(parent, (*axes, center))) +
               struct.pack("<5f", *extents, radius, height))


def packets(root):
    models = []
    for path in archives(root):
        for name, data in entries(path):
            if name.lower().endswith(".mmh") and b"NXS\001CLTH" in data:
                models.append((name[:-4].lower(), Gff(data)))
    require(models, "No PC cloth hierarchies found")
    needed = {name + ".phy" for name, _ in models}
    shapes = {}
    for path in archives(root):
        for name, data in entries(path):
            if name.lower() in needed:
                shapes[name.lower()] = list(supports(Gff(data)))

    for name, gff in models:
        support = shapes.get(name + ".phy")
        require(support, "Missing physics support for " + name)
        for tag, node, pose in hierarchy(gff):
            if tag != b"nclt":
                continue
            attachments = [values(gff, a, 6225, "I")[0]
                           for group in children(gff, node) if gff.records[group[0]][0] == b"catl"
                           for a in children(gff, group) if gff.records[a[0]][0] == b"att "]
            require(attachments == [1], "Expected colliding-shape attachment for " + name)
            _, payload = gff.blob(*node, 6232)
            # Read each field explicitly so packed offsets can vary by model.
            params = [values(gff, node, f, "f")[0] for f in (6195, 6196, 6198, 6197, 6199, 6208, 6209)]
            iterations, = values(gff, node, 6206, "I")
            flags = [values(gff, node, f, "B")[0] for f in (6216, 6217, 6219)]
            yield (struct.pack("<II7fI3B", len(payload), len(support), *params, iterations, *flags)
                   + pack_pose(pose) + payload + b"".join(support))


def main(root, executable):
    batch = list(packets(root))
    payload = struct.pack("<I", len(batch)) + b"".join(batch)
    subprocess.run([executable, "--attachments"], input=payload, check=True)


if __name__ == "__main__":
    main(Path(sys.argv[1]), sys.argv[2])
