"""Aggregate unscored Vulkan API counts between verified campaign checkpoints."""
import argparse
import csv
import json
from pathlib import Path
import re
from statistics import median

from report import WORKLOADS, read_frames, require, save_csv


GROUPS = {
    "draw_calls": ("CmdDraw",),
    "pipeline_binds": ("CmdBindPipeline",),
    "descriptor_binds": ("CmdBindDescriptorSets",),
    "descriptor_alloc_calls": ("AllocateDescriptorSets",),
    "descriptor_update_calls": ("UpdateDescriptorSets",),
    "descriptor_writes": ("DescriptorWrites",),
    "descriptor_templates": ("UpdateDescriptorSetWithTemplate",),
    "descriptor_pushes": ("CmdPushDescriptorSet",),
    "descriptor_reads": ("GetDescriptorEXT",),
    "descriptor_buffer_binds": ("CmdBindDescriptorBuffers",),
    "descriptor_buffer_offsets": ("CmdSetDescriptorBufferOffsets",),
    "descriptor_sampler_binds": ("CmdBindDescriptorBufferEmbeddedSamplers",),
    "vertex_binds": ("CmdBindVertexBuffers",),
    "index_binds": ("CmdBindIndexBuffer",),
    "passes": ("CmdBeginRender",),
    "barriers": ("CmdPipelineBarrier",),
    "shader_creations": ("CreateShaderModule",),
    "pipeline_creations": ("CreateGraphicsPipelines",),
    "blits": ("CmdBlitImage",),
    "copies": ("CmdCopyBuffer", "CmdCopyImageToBuffer"),
    "fence_waits": ("WaitForFences",),
    "semaphore_waits": ("WaitSemaphores",),
    "idle_waits": ("QueueWaitIdle", "DeviceWaitIdle"),
    "submit_calls": ("QueueSubmit",),
}


def draw_samples(text):
    """Read the engine's sparse draw statistics, separate from the per-present API counters."""
    samples = {}
    for line in text.splitlines():
        if line.startswith("dao-vk frame="):
            entry = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", line)}
            require(entry["skipped"] == 0, "Direct renderer skipped a draw")
            require(entry["frame"] not in samples, "Duplicate sample frame")
            samples[entry["frame"]] = entry
    return samples


def draw_summary(samples, selected):
    batch = [samples[int(row["frame"])] for row in selected if int(row["frame"]) in samples]
    data = {"engine_samples": len(batch)}
    for name in ("draws", "triangles", "skin", "overlays", "uploaded", "passes"):
        data["median_" + name] = median(s[name] for s in batch) if batch else ""
    return data


def summarize(folder):
    meta = json.loads((folder / "trial.json").read_text(encoding="utf-8"))
    require((folder / "verified").exists() and meta["complete"] and meta["exit"] == 0, "Unverified trial")
    require(meta["quick"], "Use short unscored runs for diagnostics")
    frames = read_frames(folder / "frames.csv", meta["resolution"])
    samples = {}
    if meta["backend"] == "direct":
        samples = draw_samples((folder / "game.log").read_text(encoding="utf-8", errors="replace"))
        require(samples and min(samples) >= 1 and max(samples) <= len(frames), "Unexpected engine trace")
    with (folder / "calls.csv").open(encoding="ascii", newline="") as src:
        reader = csv.DictReader(src)
        fields = reader.fieldnames
        records = list(reader)
    require(len(records) == len(frames), "Frame and counter logs differ")
    for frame, row in zip(frames, records):
        require(int(row["frame"]) == frame.frame, "Missing or duplicated API counts")
    columns = {k: [col for col in fields if col.startswith(stems)] for k, stems in GROUPS.items()}
    require(all(columns.values()), "Counter log has missing columns")
    for mode in WORKLOADS:
        span = meta["windows"][mode]
        selected = [c for f, c in zip(frames, records)
                    if span["start"] <= f.host_ns <= span["end"] and not f.capture]
        require(len(selected) > 0, f"No samples for {mode}")
        counts = {k: sum(int(row[col]) for col in fields for row in selected) / len(selected)
                  for k, fields in columns.items()}
        require(counts["draw_calls"] > 0, "Missing draw calls")
        yield dict(backend=meta["backend"], area=meta["area"], resolution=meta["resolution"],
                   workload=mode, presents=len(selected), **counts, **draw_summary(samples, selected))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trials", type=Path, help="Private directory of four 1080p diagnostic trial folders")
    parser.add_argument("--write", type=Path, help="New aggregate CSV")
    args = parser.parse_args()
    rows = []
    for path in sorted(args.trials.glob("*/calls.csv")):
        rows.extend(summarize(path.parent))
    expected = {(scene, mode, build) for scene in ("indoor", "forest") for mode in WORKLOADS
                for build in ("direct", "dxvk")}
    require(len(rows) == len(expected) and {(r["area"], r["workload"], r["backend"]) for r in rows} == expected,
            "Incomplete or duplicate 1080p diagnostics")
    require(all(r["resolution"] == "1920x1080" for r in rows), "Wrong resolution")
    if args.write:
        save_csv(rows, args.write)
    print("Area    Workload    Backend  Draw calls   Set binds  Set updates  Buffer offsets  Submits")
    for r in rows:
        print(f"{r['area']:<7} {r['workload']:<11} {r['backend']:<7} {r['draw_calls']:8.1f}"
              f"{r['descriptor_binds']:12.1f} {r['descriptor_update_calls']:13.1f}"
              f"{r['descriptor_buffer_offsets']:16.1f} {r['submit_calls']:8.2f}")


if __name__ == "__main__":
    main()
