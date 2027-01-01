#!/usr/bin/env python3
"""Check SDR DLSS NR captures against the expected composite on the same draw."""
import argparse
import json
from pathlib import Path
import re

import numpy as np


def image(path, w, h):
    pitch = (w * 4 + 255) // 256 * 256
    if not pitch * (h - 1) + w * 4 <= path.stat().st_size <= pitch * h:
        raise ValueError(f"unexpected footprint in {path}")
    data = np.memmap(path, dtype=np.uint8, mode="r")
    return np.ndarray((h, w), "<u4", buffer=data, strides=(pitch, 4))


def measure(file, trace, crop=None):
    _, serial, width, height, fmt = file.stem.split("-")
    w, h = int(width), int(height)
    bits = {"24": 10, "28": 8}[fmt]
    levels = (1 << bits) - 1
    shift = np.arange(3, dtype=np.uint32) * bits
    pattern = rf"NR comparison serial={serial} pair=(\d+) eye=(\d+) amount=([0-9.]+) look=(\d+)"
    tag = re.search(pattern, trace)
    if not tag:
        raise ValueError(f"no comparison metadata for {file.name}")
    pair, eye, strength, index = tag.groups()
    strength = float(strength)
    index = int(index)
    if not 0 <= strength <= 1 or index not in range(3):
        raise ValueError("unknown blend settings")

    images = {}
    for name in ("native", "neural", "blended", "scene"):
        path = file.with_name(file.name.replace("native-", name + "-", 1))
        if name != "scene" or path.is_file():
            images[name] = image(path, w, h)
    if crop:
        x, y, cw, ch = crop
        if x < 0 or y < 0 or cw <= 0 or ch <= 0 or x + cw > w or y + ch > h:
            raise ValueError("crop must fit within the native image")
        images = {k: v[y:y+ch, x:x+cw] for k, v in images.items()}
        w, h = cw, ch

    counts = dict(pixels=w * h, raw_changed=0, changed=0, protected=0,
                  protected_raw_changed=0, protected_changed=0, alpha_changed=0, mismatch=0)
    total = 0.
    mean = np.zeros(3)
    peak_error = 0
    for start in range(0, h, 64):
        region = slice(start, start + 64)
        def rgb(name):
            return ((images[name][region, :, None] >> shift) & levels).astype(np.float32)
        original = rgb("native")
        delta = rgb("neural") - original
        actual = rgb("blended")
        raw = np.max(np.abs(delta), axis=2)
        changed = np.any(actual != original, axis=2)
        counts["changed"] += int(changed.sum())
        counts["raw_changed"] += int(np.count_nonzero(raw))
        counts["alpha_changed"] += int(np.count_nonzero(
            (images["native"][region] ^ images["blended"][region]) >> (3 * bits)))
        total += np.abs(actual - original).sum(dtype=np.float64)
        mean += (actual - original).sum(axis=(0, 1), dtype=np.float64)
        weight = np.full_like(raw, strength)
        if "scene" in images:
            diff = np.max(np.abs(rgb("scene") - original), axis=2) / levels
            t = np.clip((diff - .004) * 80, 0, 1)
            protected = t >= 1
            counts["protected"] += int(protected.sum())
            counts["protected_raw_changed"] += int(np.count_nonzero(protected & (raw != 0)))
            counts["protected_changed"] += int(np.count_nonzero(protected & changed))
            weight *= 1 - t*t*(3 - 2*t)
        if index < 2:
            excess = np.maximum(0., raw / levels - (.065 if index == 0 else .12))
            weight /= 1. + excess * (5 if index == 0 else 2)
            lum = np.sum(delta * np.array([.2126, .7152, .0722], np.float32), axis=2)
            delta += (.20 if index == 0 else .08) * (lum[..., None] - delta)
        prediction = np.rint(np.clip(original + weight[..., None] * delta, 0, levels))
        error = np.max(np.abs(actual - prediction), axis=2)
        peak_error = max(peak_error, int(error.max()))
        counts["mismatch"] += int(np.count_nonzero(error > 1))
    problems = []
    for key in ("mismatch", "alpha_changed", "protected_changed"):
        if counts[key]:
            problems.append(key)
    if strength == 0 and counts["changed"]:
        problems.append("native comparison not exact")
    if strength > 0 and counts["raw_changed"] and not counts["changed"]:
        problems.append("no visible change, check scene mask and strength")
    return dict(serial=int(serial), pair=int(pair), eye=int(eye), strength=strength, look=index,
                scene="scene" in images, max_code_error=peak_error,
                mean_change_8bit=round(total * 255 / (levels * w * h * 3), 4),
                mean_rgb_shift_8bit=(mean * 255 / (levels * w * h)).round(4).tolist(),
                **counts, errors=problems)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("native", nargs="+", type=Path)
    parser.add_argument("--crop", type=int, nargs=4, metavar=("X", "Y", "WIDTH", "HEIGHT"))
    args = parser.parse_args()
    contents = args.log.read_text(errors="replace")
    results = [measure(f, contents, args.crop) for f in args.native]
    print(json.dumps(results, indent=2))
    raise SystemExit(any(r["errors"] for r in results))
