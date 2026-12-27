"""Check the portable provider against Python's UTF-8 encoder."""
from pathlib import Path
import subprocess
import sys
import tempfile


def main(executable):
    with tempfile.TemporaryDirectory() as temp:
        reference = Path(temp) / "utf8.bin"
        with reference.open("wb") as stream:
            for start, stop in ((0, 0xD800), (0xE000, 0x110000)):
                for index in range(start, stop, 8192):
                    codes = range(index, min(stop, index + 8192))
                    stream.write("".join(map(chr, codes)).encode("utf-8"))
        subprocess.run([Path(executable).resolve(), reference.name], cwd=temp, check=True)


if __name__ == "__main__":
    main(sys.argv[1])
