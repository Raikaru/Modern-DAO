"""Compile selected engine function bodies without the renderer or game loop."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1] / "source/src"


def cloth_output(out: Path):
    """Use the engine's field-by-field conversion, with no SDK layout assumptions."""
    path = ROOT / "Physics/PhysicsNxConversions.cpp"
    text = path.read_text(encoding="utf-8")
    start = text.index("NxMeshData __cdecl CopyNamedDesc(const MeshFootprint *s)\n{")
    end = text.index("\n}\n", start) + 3
    body = text[start:end]
    if "return dst;" not in body or body.count("{") != body.count("}"):
        raise ValueError("Review CopyNamedDesc in " + str(path))
    (out / "cloth_output.inl").write_text(body, encoding="utf-8")


def forest_lods(out: Path):
    """Use the same game bodies with the direct and grouped LOD call paths."""
    path = ROOT / "Rendering/SpeedTreeForest.cpp"
    text = path.read_text(encoding="utf-8")

    def unit(start, end):
        begin = text.index(start)
        stop = text.index(end, begin)
        fragment = text[begin:stop].strip()
        if fragment.count("{") != fragment.count("}"):
            raise ValueError("Review function boundary in " + str(path))
        return fragment + "\n"

    methods = unit("// FUNCTION: 0x0052CD60", "// FUNCTION: 0x0052CE50")
    methods += unit("// FUNCTION: 0x0052CF20", "// FUNCTION: 0x0052CF30")
    methods += unit("// FUNCTION: 0x0052CF40", "// FUNCTION: 0x0052CF60")
    methods += "namespace GraphicsStructures {\n"
    methods += unit("#define SPEEDTREE_LOD_MAX", "// FUNCTION: 0x00536200")
    methods += unit("// FUNCTION: 0x00536390", "// FUNCTION: 0x00536430")
    methods += "}\n"
    if "vegetation::evaluate(queries.data()" not in methods or "vegetation::evaluate(*model, lod)" not in methods:
        raise ValueError("Review LOD call paths in " + str(path))
    (out / "forest_lods.inl").write_text(methods, encoding="utf-8")
