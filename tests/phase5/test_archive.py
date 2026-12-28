"""Run the production file providers on generated ERF and GFF test records."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def archive(length):
    offset = 32 + 72
    header = "ERF V2.0".encode("utf-16-le") + struct.pack("<I12x", 1)
    record = struct.pack("<64sII", "sample".encode("utf-16-le"), offset, length)
    pattern = bytes(range(256))
    return header + record + (pattern * ((length + 255) // 256))[:length]


def header(kind):
    return b"GFF V4.0PC  " + kind + b"V1.0" + struct.pack("<II", 1, 28)


def main(executable):
    executable = Path(executable).resolve()
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        core = root / "packages/core/data"
        campaign = root / "modules/single player"
        area = campaign / "data"
        core.mkdir(parents=True)
        area.mkdir(parents=True)
        core_file = core / "core copy.erf"
        # Cover an exact 256 KiB block and a short final block, including
        # embedded zero, CR/LF and the DOS text-mode end-of-file byte.
        sample = archive(262144 - 104)
        extra = archive(262144 + 75)
        core_file.write_bytes(sample)
        (area / "map.erf").write_bytes(extra)
        (campaign / "singleplayer.cif").write_bytes(header(b"CIF "))
        save = root / "test save.das"
        save.write_bytes(header(b"SAVE"))

        def run(*args, success=True):
            result = subprocess.run([executable, *args], cwd=root, capture_output=True, timeout=20)
            if result.returncode != (0 if success else 1):
                raise RuntimeError(f"Unexpected exit {result.returncode} {result.stderr!r}")
            return json.loads(result.stdout) if success else None

        quick = run(".")
        if quick["save_checked"] or quick["archive_bytes_compared"] or quick["gff_bytes_compared"]:
            raise RuntimeError("Fast mode accessed optional inputs")
        args = ("--compare-streams", ".", save.name)
        expected = dict(archives=2, archive_bytes=len(sample) + len(extra), directory_entries=2,
                        index_bytes_read=208, campaign_header=True, save_checked=True,
                        archive_bytes_compared=len(sample) + len(extra), gff_bytes_compared=56,
                        auto_high_texture_pack=2)
        if run(*args) != expected:
            raise RuntimeError("Incorrect full archive or stream results")
        textures = root / "packages/core/textures"
        medium, high = textures / "medium", textures / "high"
        medium.mkdir(parents=True)
        high.mkdir()

        def check_level(level):
            # Include the trailing slash passed by EclipseGame.
            if run("./")["auto_high_texture_pack"] != level:
                raise RuntimeError("Incorrect automatic texture recommendation")

        (medium / "directory.erf").mkdir()
        pack = medium / "texturepack.ERF"
        pack.write_bytes(sample[:16])
        check_level(2)
        pack.write_bytes(sample)
        (high / "empty.erf").touch()
        check_level(1)
        (high / "texturepack.erf").write_bytes(extra)
        check_level(2)
        pack.unlink()
        check_level(2)
        for invalid in (sample[:15], sample[:101], sample[:-1], sample[:96] + bytes([255]) * 8 + sample[104:]):
            core_file.write_bytes(invalid)
            run(*args, success=False)
        core_file.write_bytes(sample)
        save.write_bytes(header(b"CIF "))
        run(*args, success=False)
        save.write_bytes(header(b"SAVE"))
        (campaign / "singleplayer.cif").write_bytes(header(b"CIF ")[:-1])
        run(*args, success=False)


if __name__ == "__main__":
    main(sys.argv[1])
