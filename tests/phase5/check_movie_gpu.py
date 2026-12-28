"""Prepare or run an optional CUDA check using only synthetic pixel data.

Run the movie_vectors test program to produce the JSON input. The local
preparation step reads numbers, verifies geometry, and creates a self-contained
Python script. Run that script on a CUDA machine with PyTorch. It never creates
a cloud session or installs software on its own.
"""
import json
from pathlib import Path
import sys


def validate(vectors):
    seen = set()
    for row in vectors:
        w, h, sw, sh, crop, x0, y0, x1, y1 = row
        if (not all(type(i) is int and 0 < i <= 8192 for i in (w, h, sw, sh)) or
                (sw, sh) != (1280, 720) or crop not in (0, 1)):
            raise ValueError("Invalid display or source size")
        scale = (max if crop else min)(w / sw, h / sh)
        dx, dy = (w - sw * scale) / 2, (h - sh * scale) / 2
        if not all(abs(a - b) <= 0.001 for a, b in zip((x0, y0, x1, y1), (dx, dy, w - dx, h - dy))):
            raise ValueError("Provider geometry differs from the reference")
        seen.add((w, h, crop))
    if len(vectors) != 30 or len(seen) != 30 or not all((w, h, 1 - c) in seen for w, h, c in seen):
        raise ValueError("Expected a pair of rectangles for each of 15 displays")


def check(vectors):
    import torch
    from torch.nn.functional import grid_sample
    validate(vectors)
    device = torch.device("cuda")
    if not torch.cuda.is_available():
        raise RuntimeError("This optional test needs a CUDA device")
    name = torch.cuda.get_device_name(0)
    # A bilinear polynomial sampled at texel centers has an exact analytical
    # value at every interpolated location. Clamp to the last texel at edges.
    def centers(n):
        return torch.arange(n, device=device, dtype=torch.float32) + 0.5
    sw, sh = vectors[0][2:4]
    u, v = torch.meshgrid(centers(sw) / sw, centers(sh) / sh, indexing="xy")
    texture = torch.stack((u, v, u * v, torch.ones_like(u))).contiguous().unsqueeze(0)
    worst = 0.0
    pixels = covered = failures = edge_ties = 0
    for w, h, _, _, crop, x0, y0, x1, y1 in vectors:
        scale = (max if crop else min)(w / sw, h / sh)
        # Feed the provider quad to the sampler. Compute expected coverage
        # separately in double precision from the two aspect ratios.
        gx = (centers(w) - x0) * (2.0 / (x1 - x0)) - 1.0
        gy = (centers(h) - y0) * (2.0 / (y1 - y0)) - 1.0
        refx = (centers(w).double() - w / 2) / (sw * scale) + 0.5
        refy = (centers(h).double() - h / 2) / (sh * scale) + 0.5
        validx = (refx >= 0) & (refx < 1)
        validy = (refy >= 0) & (refy < 1)
        x = refx.clamp(0.5 / sw, 1 - 0.5 / sw).float()[None, :]
        y = refy.clamp(0.5 / sh, 1 - 0.5 / sh).float()[:, None]
        for top in range(0, h, 384):
            span = slice(top, top + 384)
            grid = torch.stack(torch.meshgrid(gx, gy[span], indexing="xy"), dim=-1)
            result = grid_sample(texture, grid[None], mode="bilinear",
                                 padding_mode="border", align_corners=False)[0]
            inside = ((grid >= -1) & (grid < 1)).all(dim=-1)
            expected = validx[None, :] & validy[span, None]
            # An exactly half-pixel edge depends on the rasterizer's tie rule.
            ties = ((refx.abs() < 1e-12) | ((refx - 1).abs() < 1e-12))[None, :] | (
                (refy[span].abs() < 1e-12) | ((refy[span] - 1).abs() < 1e-12))[:, None]
            mismatch = inside != expected
            failures += int((mismatch & ~ties).sum().item())
            edge_ties += int((mismatch & ties).sum().item())
            covered += int(inside.sum().item())
            pixels += inside.numel()
            both = expected & inside
            error = torch.maximum((result[0] - x).abs(), (result[1] - y[span]).abs())
            error = torch.maximum(error, (result[2] - x * y[span]).abs())
            error = torch.maximum(error, (result[3] - 1).abs())
            err = float(torch.where(both, error, 0).amax().item())
            if not 0.0 <= err < 2e-6:
                raise RuntimeError(f"Interpolation error {err} on {w} x {h}")
            worst = max(worst, err)
    if failures or covered <= 0:
        raise RuntimeError(f"Coverage differs at {failures} pixel centers")
    print(json.dumps(dict(gpu=name, torch_version=str(torch.__version__), cases=len(vectors),
                          pixel_centers=pixels, inside_quad=covered, max_abs_error=worst,
                          coverage_errors=failures, boundary_tie_differences=edge_ties)))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit("Usage: python check_movie_gpu.py vectors.json new_script.py")
    data = json.loads(Path(sys.argv[1]).read_text(encoding="utf8"))
    validate(data)
    template = Path(__file__).read_text(encoding="utf8").split('if __name__ == "__main__":', 1)[0]
    with Path(sys.argv[2]).open("x", encoding="utf8") as output:
        output.write(template + "check(" + json.dumps(data, allow_nan=False) + ")\n")
