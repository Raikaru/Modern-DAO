"""Build the indexed starter graphics from a sphere and a tiled platform."""
import math
import struct
import sys
import zlib
from pathlib import Path


def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))


def gradient(a, b, count):
    return [bytes(round(x + (y - x) * i / (count - 1)) for x, y in zip(a, b)) for i in range(count)]


palette = b"".join(gradient((13, 19, 33), (33, 60, 78), 32) +
                   gradient((20, 42, 61), (115, 169, 192), 64) +
                   gradient((24, 133, 122), (133, 250, 174), 128) +
                   gradient((133, 250, 174), (238, 255, 240), 32))


def pixel(x, y, background):
    if background:
        grid = min((x*0.5 + y) % 24, (x*0.5 - y) % 24)
        return max(0, 16 - int(math.hypot(x, y)*.15)) + (5 if grid < .5 else 0)
    # A ball suspended above the center of the platform.
    a, b = (x + 3) / 29, (y + 15) / 29
    r2 = a*a + b*b
    if r2 <= 1:
        z = math.sqrt(1 - r2)
        light = max(0, .58*z - .44*a - .68*b)
        highlight = max(0, .9*z - .23*a - .36*b)**32
        return min(255, int(96 + 122*light + 50*highlight + 15*(1-z)))
    diamond = abs(x)*.5 + abs(y - 22)
    if diamond < 25:
        shadow = max(0, 1 - ((x+2)/25)**2 - ((y-20)/10)**2)
        grid = min((x*.5+y+3) % 12.5, (x*.5-y-3) % 12.5)
        if diamond > 23.5:
            return 95
        return int(76 + (8 if grid < .6 else 0) - 42*shadow)
    if abs(x)*.5 + abs(y - 29) < 25:
        return 53 if x < 0 else 39
    return max(0, 31 - int(math.hypot(x, y + 28)*.32))


def graphic(name, width, height):
    data = bytearray()
    for y in range(height):
        data.append(0)  # PNG filter type
        for x in range(width):
            data.append(pixel((x - width/2)*128/height, y*128/height - 64, name == "bg"))
    header = struct.pack(">2I5B", width, height, 8, 3, 0, 0, 0)
    path = Path(sys.argv[1]) / (name + ".png")
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"PLTE", palette) +
                     chunk(b"IDAT", zlib.compress(data, 9)) + chunk(b"IEND", b""))


graphic("icon0", 128, 128)
graphic("bg", 840, 500)
graphic("startup", 280, 158)
