"""Converts the display screenshots (.pgm, black/white) to .png.

The PNG is drawn to look like the Sharp memory LCD (dark pixels on a pale
grey-green background) and scaled up 2x so it stays sharp in documents.
Standard library only (zlib + struct), so no extra packages are needed.

    python pgm_to_png.py <folder>
"""
import os
import struct
import sys
import zlib

SCALE = 2
WHITE = (0xD8, 0xDC, 0xD2)   # reflective LCD background
BLACK = (0x1E, 0x22, 0x26)


def read_pgm(path):
    with open(path, "rb") as f:
        data = f.read()
    # header: P5 \n W H \n 255 \n
    parts = data.split(b"\n", 3)
    w, h = (int(x) for x in parts[1].split())
    return w, h, parts[3]


def write_png(path, w, h, pixels):
    rows = []
    for y in range(h):
        line = bytearray([0])  # filter type 0
        for x in range(w):
            line += bytes(WHITE if pixels[y * w + x] else BLACK)
        rows.append(bytes(line))
    raw = b"".join(rows)

    def chunk(tag, body):
        c = struct.pack(">I", len(body)) + tag + body
        return c + struct.pack(">I", zlib.crc32(tag + body) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def convert(path):
    w, h, data = read_pgm(path)
    big = []
    for y in range(h * SCALE):
        sy = y // SCALE
        for x in range(w * SCALE):
            big.append(data[sy * w + x // SCALE] > 127)
    write_png(path[:-4] + ".png", w * SCALE, h * SCALE, big)


if __name__ == "__main__":
    folder = sys.argv[1] if len(sys.argv) > 1 else "."
    for name in sorted(os.listdir(folder)):
        if name.endswith(".pgm"):
            convert(os.path.join(folder, name))
            print("wrote", name[:-4] + ".png")
