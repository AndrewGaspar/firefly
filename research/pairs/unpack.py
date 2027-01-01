#!/usr/bin/env python3
"""Export SDR burst RGB samples to PNG without reducing the source precision."""
import argparse
from pathlib import Path
import struct
import zlib

import numpy as np
from PIL import Image


def chunk(name, data):
    return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))


def unpack(path):
    _, serial, width, height, fmt = path.stem.split("-")
    w, h = int(width), int(height)
    if w <= 0 or h <= 0 or w % 64 or path.stat().st_size != w * h * 4:
        raise ValueError(f"Unexpected row pitch or file size for {path}")
    target = path.with_suffix(".png")
    if fmt == "28":
        with Image.frombytes("RGBA", (w, h), path.read_bytes()) as image:
            image.convert("RGB").save(target, compress_level=1)
    elif fmt == "24":
        # D3D R10G10B10A2_UNORM, little endian. PNG RGB16 is big endian.
        pixels = np.fromfile(path, dtype="<u4").reshape(h, w)
        rows = np.zeros((h, 1 + 6 * w), dtype=np.uint8)  # no filter
        samples = rows[:, 1:].view(">u2").reshape(h, w, 3)
        for channel in range(3):
            v = (pixels >> (10 * channel)) & 1023
            samples[:, :, channel] = (v << 6) | (v >> 4)
        with target.open("wb") as file:
            file.write(b"\x89PNG\r\n\x1a\n")
            file.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 16, 2, 0, 0, 0)))
            file.write(chunk(b"IDAT", zlib.compress(rows, level=1)))
            file.write(chunk(b"IEND", b""))
    else:
        raise ValueError(f"Unsupported DXGI format {fmt}")
    return target


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", type=Path, nargs="+")
    for path in parser.parse_args().captures:
        print(unpack(path))
