#!/usr/bin/env python3
"""Compare RGB components of the UI probe snapshots. Requires NumPy."""

import argparse
from pathlib import Path
import re

import numpy as np


def compare(log):
    metadata = {}
    files = {}
    for line in log.read_text(errors="replace").splitlines():
        match = re.search(r"UI candidate (\w+) (\d+)x(\d+) format=(\d+) pitch=(\d+)", line)
        if match:
            address, *values = match.groups()
            metadata[address] = tuple(map(int, values))
        match = re.search(r"UI readback ([\w-]+\.raw): \d+ bytes from (\w+)", line)
        if match:
            name, address = match.groups()
            path = log.parent / name
            if path.exists() and address in metadata:
                w, h, fmt, pitch = metadata[address]
                image = np.ndarray((h, w), dtype="<u4", buffer=np.memmap(path, mode="r"),
                                   strides=(pitch, 4))
                files[name] = (address, fmt, image)
    for name in ("ui-final.raw", "ui-final2.raw"):
        if name not in files:
            raise ValueError(f"Missing {name} or resource metadata in the log")
        _, fmt, final = files[name]
        mask = {24: 0x3fffffff, 28: 0xffffff}[fmt]
        print(name)
        for item, (address, other_format, image) in sorted(files.items()):
            if item == name or other_format != fmt or final.shape != image.shape:
                continue
            diff = ((image ^ final) & mask) != 0
            n = int(diff.sum())
            summary = "exact RGB"
            if n:
                x = np.flatnonzero(diff.any(axis=0))
                y = np.flatnonzero(diff.any(axis=1))
                summary = (f"{n} differing pixels ({100*n / final.size:.3f}%), "
                           f"x {x[0]}–{x[-1]}, y {y[0]}–{y[-1]}")
            print(f"  {item}  {address[-8:]}  {summary}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path, help="mod log with the accompanying raw files")
    compare(parser.parse_args().log)
