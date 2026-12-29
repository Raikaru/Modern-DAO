"""Generate the original indexed LiveArea artwork without game files."""
from math import cos, hypot, sin
from pathlib import Path
import struct
import sys
import zlib


def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag+data))


def gradient(a, b):
    return b"".join(bytes(round(x+(y-x)*i/63) for x, y in zip(a, b)) for i in range(64))


palette = (gradient((9, 20, 26), (51, 89, 86)) + gradient((51, 89, 86), (127, 168, 136)) +
           gradient((132, 165, 134), (255, 211, 137)) + gradient((255, 211, 137), (255, 250, 202)))


def pixel(x, y, bg):
    x += 64
    if bg:
        y = 1.3*y - 3
    sun = hypot(x-73, y-42)
    c = 244 if sun < 19 else min(191, round(55 + y*1.8 + 32*cos(sun/35)))
    if y > 31 + abs(24-x)*.72 + 3*sin(x*.25) or y > 41 + abs(102-x)*.63:
        c = 93 if y < 65 else 74
    if y > 67 + 5*sin(x/16):
        c = max(25, int(125-y*.72))
        if abs(x-65-12*sin((y-66)/10)) < 1+(y-64)**2*.0038:
            c = int(200-.8*(y-66))
    for tx, ty, height in ((2, 17, 107), (119, 29, 88), (99, 50, 51), (15, 47, 67), (27, 28, 67)):
        h = (y-ty)/height
        if h < 0:
            continue
        dx = abs(x-tx)/height
        if dx < .023 or (h <= .88 and dx < (.21*h+.011+.032*sin(h*34))):
            c = 10 if height > 65 else 25
    if y > 108 + 11*sin(x/30-.55) and abs(x-64) > 19+(y-110)*1.5:
        c = 6
    if not bg and abs(hypot(x-64, y-64)-58) < 1:
        c = 170
    return max(0, min(255, int(c)))


def paint(name, width, height):
    pixels = bytearray()
    for y in range(height):
        pixels.append(0)
        for x in range(width):
            pixels.append(pixel((x-width/2)*128/height, y*128/height, name == "bg"))
    header = struct.pack(">2I5B", width, height, 8, 3, 0, 0, 0)
    target = Path(sys.argv[1]) / (name + ".png")
    target.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"PLTE", palette) +
                       chunk(b"IDAT", zlib.compress(pixels, 9)) + chunk(b"IEND", b""))


paint("icon0", 128, 128)
paint("bg", 840, 500)
paint("startup", 280, 158)
