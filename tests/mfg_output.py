#!/usr/bin/env python3
"""Check real and generated stereo on Sight Vulkan presents, including both eyes' time samples."""

import argparse
import json
from pathlib import Path
import re
import struct
import sys

import numpy as np

import mfg_trace
import pair_trace
import pair_views


def read_ring(data, swapchain):
    """Decode only committed per-present records from a private Quiver layer ring snapshot."""
    # quiver_perf.h v1. The layer's generated flag is based on Reflex, not frame identity.
    magic, ver, size, stride, clock, slots, producer, freq = struct.unpack_from("<8s4HIIQ", data)
    if (magic, ver, size, stride, clock, producer, freq) != (b"QUQVRING", 1, 4096, 128, 2, 1, 10**9):
        raise ValueError("unsupported Quiver ring")
    if not 16 <= slots <= 8192 or slots & (slots - 1) or len(data) != size + slots * stride:
        raise ValueError("invalid ring size")
    reserve, = struct.unpack_from("<Q", data, 64)
    rows = []
    for k in range(max(0, reserve - slots), reserve):
        commit, metric, flags, count, chain, _, t, *f = struct.unpack_from("<QHBBIQq12q", data, size + k % slots * stride)
        if commit == k + 1 and metric == 1 and count >= 8 and (swapchain is None or chain == swapchain) and f[0] == t:
            rows.append((f[6], t, f[4], flags))
    return rows


def luminance(path, meta):
    h, w = meta["height"], meta["width"]
    if w % 2 or meta["row_bytes"] != w * 4 or meta["bytes_per_pixel"] != 4 or meta["color_space"] != 0:
        raise ValueError("need tightly packed SDR, 8-bit or 10-bit")
    fmt = meta["format"]
    if fmt in (37, 43, 44, 50, 51, 57):  # Vulkan R8G8B8A8 / BGRA / A8B8G8R8
        pixels = np.fromfile(path, np.uint8).reshape(h, w, 4)
        r, g, b = (pixels[:, :, k].astype(np.float32) for k in ((2, 1, 0) if fmt in (44, 50) else (0, 1, 2)))
    elif fmt in (58, 64):  # A2R10G10B10 / A2B10G10R10
        pixels = np.fromfile(path, "<u4").reshape(h, w)
        shifts = (0, 10, 20) if fmt == 64 else (20, 10, 0)
        r, g, b = (((pixels >> k) & 1023).astype(np.float32) * (255 / 1023) for k in shifts)
    else:
        raise ValueError(f"unsupported Vulkan format {fmt}")
    return tuple(np.hsplit(0.299 * r + 0.587 * g + 0.114 * b, 2))


def decode(eyes, swap=False):
    words = []
    for i, eye in enumerate(eyes):
        cells = eye[-1, :16]
        if np.any((cells > 24) & (cells < 231)):
            raise ValueError("blurred or missing frame marker")
        tag = sum(int(v > 128) << bit for bit, v in enumerate(cells))
        if tag >> 12 != 10 or ((tag >> 8) & 1) != (i ^ swap):
            raise ValueError("wrong eye or missing frame marker")
        words.append((tag & 255, (tag >> 9) & 7))
    if words[0] != words[1]:
        raise ValueError("eyes from different time samples")
    return words[0]


def phases(start, end, between, radius):
    """Track texture from one real view toward the next during a slow horizontal pan."""
    h, w = start.shape
    # Dense enough to cover thin texture at 4K, with non-overlapping samples.
    xs = np.arange(radius + 4, w - radius - 4, max(7, w // 112))
    ys = np.arange(9, h - 9, max(9, h // 64))
    points = np.column_stack([a.ravel() for a in np.meshgrid(xs, ys)])
    pts = pair_views.textured(start, points, 5)
    dx, dy, _, good, _ = pair_views.match(start, end, pts, radius)
    mult = len(between) + 1
    useful = good.astype(bool) & (abs(dx) >= max(4, mult * 1.5)) & (abs(dy) <= 1)
    pts, dx = pts[useful], dx[useful]
    if len(dx) < 20:
        raise ValueError(f"only {len(dx)} moving patches between real frames")
    rows = []
    for n, image in enumerate(between, 1):
        distance, v, _, confident, _ = pair_views.match(start, image, pts, radius)
        keep = confident.astype(bool) & (abs(v) <= 1)
        if keep.sum() < max(20, len(pts) * 0.25):
            raise ValueError(f"only {keep.sum()}/{len(pts)} reliable patches in interpolation {n}")
        # Measure error in output intervals. Copying either neighbor is a full interval off.
        progress = mult * distance[keep] / dx[keep]
        rows.append({"tracks": int(keep.sum()), "phase": round(float(np.median(progress)), 3),
                     "p75_error": round(float(np.percentile(abs(progress - n), 75)), 3)})
    return rows


def verify_images(pairs, marks, mult, radius):
    errors = []
    samples = []
    repeats = []
    for i, (pair, index) in enumerate(marks):
        if index >= mult:
            errors.append(f"frame {i}: index {index} incompatible with {mult}x")
        if i:
            prev, last = marks[i-1]
            want = ((prev + (last == 0)) % 256, (last + 1) % mult)
            if (pair, index) != want:
                errors.append(f"frame {i}: expected {want}, saw {(pair, index)}")
            for eye in range(2):
                # Ignore the entire row containing the marker.
                if np.array_equal(pairs[i][eye][:-1], pairs[i-1][eye][:-1]):
                    repeats.append([i, eye])
                    if mult > 1:
                        errors.append(f"frame {i}: repeated eye {eye}")
    if errors:
        return {"errors": errors, "repeated_eyes": repeats}
    spatial = pair_views.analyze(pairs, radius=radius)
    errors.extend(spatial["errors"])
    real = [i for i, (_, index) in enumerate(marks) if not index]
    if len(real) < 2:
        errors.append("no complete interval bounded by real pairs")
    for first, last in zip(real, real[1:]):
        if mult == 1:
            break
        phases_lr = []
        for eye in range(2):
            try:
                rows = phases(pairs[first][eye], pairs[last][eye],
                              [p[eye] for p in pairs[first + 1:last]], radius)
            except ValueError as e:
                errors.append(f"frame {first}, eye {eye}: {e}")
                continue
            phases_lr.append(rows)
            for n, row in enumerate(rows, 1):
                if abs(row["phase"] - n) > 0.45 or row["p75_error"] > 0.7:
                    errors.append(f"frame {first+n}, eye {eye}: wrong motion phase")
        if len(phases_lr) == 2:
            for n, (left, right) in enumerate(zip(*phases_lr), 1):
                if abs(left["phase"] - right["phase"]) > 0.35:
                    errors.append(f"frame {first+n}: eyes out of step")
        samples.append({"from": first, "to": last, "eyes": phases_lr})
    return {"spatial": spatial["disparity"], "intervals": samples, "errors": errors,
            "repeated_eyes": repeats, "motion": spatial.get("motion")}


def single(folder, pattern):
    files = list(folder.glob(pattern))
    if len(files) != 1:
        raise ValueError(f"expected one {pattern} in {folder}")
    return files[0]


def link_trace(lines, marks, metadata, mult, quality=False, neural=False):
    """Match low-byte camera IDs to full IDs using the Wine QPC and Sight clocks."""
    events = mfg_trace.parse(lines)
    candidates = []
    for pair, group in events.items():
        if pair % 256 != marks[0][0]:
            continue
        real = [r for kind, r in group if kind == "real"]
        # Allow asynchronous Wine submission, but never pick an ambiguous wrap.
        if len(real) == 1 and abs(int(real[0]["qpc"]) / int(real[0]["frequency"])
                                  - metadata[0]["time_mono_ns"] / 1e9) < 0.5:
            candidates.append(pair)
    if len(candidates) != 1:
        raise ValueError(f"no unique tag and QPC association: {candidates}")
    first = last = candidates[0]
    for mark, meta in zip(marks, metadata):
        last += int(last % 256 != mark[0])
        group = events.get(last, [])
        qpcs = [int(r["qpc"]) for kind, r in group if kind != "evaluate" and int(r.get("index", 0)) == mark[1]]
        freq = [int(r["frequency"]) for kind, r in group if kind == "real"]
        if (last % 256 != mark[0] or len(qpcs) != 1 or len(freq) != 1 or
                abs(qpcs[0] / freq[0] - meta["time_mono_ns"] / 1e9) >= 0.5):
            raise ValueError(f"present {meta['present']}: no matching DXGI time sample")
    return verify_trace(lines, events, first, last, mult, (metadata[0]["width"], metadata[0]["height"]),
                        quality, neural)


def verify_trace(lines, events, first, last, mult, extent, quality=False, neural=False):
    # Keep timestamp matching limited to presentation events. The extra neural
    # records precede generation but carry no presentation clock of their own.
    if neural:
        events = mfg_trace.parse(lines, neural=True)
    stats = mfg_trace.check(events, first, last, mult, neural=neural)
    cameras = pair_trace.check(lines, first=first, last=last, minimum=last - first + 1, gpu=True)
    if not cameras["ok"]:
        raise ValueError(f"camera history or GPU mismatch: {cameras['errors']}")
    if quality and tuple(extent) != (3840, 2160):
        raise ValueError("the Quality K check requires 3840x2160 output")
    target = ("DLSS evaluated depth=2560x1440 mode=3 scale=0" if quality
              else f"DLSS evaluated depth={extent[0]}x{extent[1]} mode=6 ")
    requested = matched = False
    for line in lines:
        if "DLSS evaluated depth=" in line:
            matched = target in line
        if " enabled=" in line and " method=" in line and " dlaa=" in line:
            fields = dict(re.findall(r"(\w+)=([^\s]+)", line))
            if quality:
                mode = fields["dlaa"] == "0" and fields["scale"] == "3" and fields["model"] == "11"
            else:
                mode = fields["dlaa"] == "1" or fields["scale"] == "6"
            requested = mode and int(fields["mfg"]) == mult
        if "MFG real pair=" in line:
            pair = int(line.split("MFG real pair=")[1].split()[0])
            if first <= pair <= last and not (matched and requested):
                label = "4K Quality K" if quality else "native DLAA"
                raise ValueError(f"pair {pair}: missing {label} or generation configuration")
    return {"first": first, "last": last, "camera_checks": cameras["counts"], "present": stats}


def read_burst(folder):
    indices = [p for p in folder.glob("burst-*.json") if p.stem.count("-") == 1]
    if len(indices) != 1:
        raise ValueError("expected one Sight burst")
    index = indices[0]
    summary = json.loads(index.read_text())
    if summary.get("ended") or not 2 <= summary["frames"] <= 16:
        raise ValueError(f"incomplete burst: {summary}")
    metadata, pairs = [], []
    for n in range(summary["frames"]):
        stem = folder / f"{index.stem}-{n}"
        meta = json.loads(stem.with_suffix(".json").read_text())
        if metadata and (meta["swapchain"] != metadata[0]["swapchain"] or
                         meta["present"] != metadata[-1]["present"] + 1 or
                         meta["time_mono_ns"] <= metadata[-1]["time_mono_ns"]):
            raise ValueError("nonconsecutive layer presents")
        metadata.append(meta)
        pairs.append(luminance(stem.with_suffix(".raw"), meta))
    ring = read_ring(single(folder, "layer-*.ring").read_bytes(), metadata[0]["swapchain"])
    lookup = {(s, t) for s, t, result, _ in ring if result == 0}
    for m in metadata:
        if (m["present"], m["time_mono_ns"]) not in lookup:
            raise ValueError(f"present {m['present']} missing or failed in Sight ring")
    return pairs, metadata, ring, summary


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("folder", type=Path)
    p.add_argument("--multiplier", type=int, choices=range(1, 7))
    p.add_argument("--swap", action="store_true")
    logs = p.add_mutually_exclusive_group()
    logs.add_argument("--dlaa-log", type=Path, help="correlate to the same Wine run's DLAA + MFG trace")
    logs.add_argument("--quality-log", type=Path, help="require 4K Quality K + MFG instead of native DLAA")
    p.add_argument("--neural", action="store_true", help="also require both eyes' neural evaluations")
    p.add_argument("--untagged", action="store_true", help="inspect stereo motion without classifying frames")
    p.add_argument("--radius", type=int, default=48, help="horizontal search in packed-eye pixels")
    args = p.parse_args()
    if args.untagged and (args.multiplier not in (1, None) or args.swap):
        p.error("generation and eye identity checks need final presenter markers")
    if not args.untagged and args.multiplier is None:
        p.error("choose --multiplier for tagged frames or --untagged for a release build")
    log = args.dlaa_log or args.quality_log
    if log and (args.untagged or args.multiplier == 1):
        p.error("log verification requires tagged generated frames")
    if args.neural and not log:
        p.error("--neural requires --dlaa-log or --quality-log")
    pairs, metadata, ring, summary = read_burst(args.folder)
    marks = ([(i, 0) for i in range(len(pairs))] if args.untagged
             else [decode(pair, args.swap) for pair in pairs])
    result = verify_images(pairs, marks, args.multiplier or 1, args.radius)
    if args.untagged and args.multiplier is None and result["repeated_eyes"]:
        result["errors"].append("repeated eye during untagged pan")
    result["identity"] = "unknown" if args.untagged else "tagged"
    if log and not result["errors"]:
        result["trace"] = link_trace(log.read_text(errors="replace").splitlines(),
                                     marks, metadata, args.multiplier, bool(args.quality_log), args.neural)
    first = metadata[0]["time_mono_ns"]
    times = [t for _, t, _, _ in ring if first - 2_000_000_000 <= t < first]
    if len(times) > 2:
        result["before_capture"] = mfg_trace.pacing(np.diff(times) / 1e6)
    result.update(capture=summary, extent=[metadata[0]["width"], metadata[0]["height"]],
                  tags=None if args.untagged else marks,
                  present_ms=(np.diff([m["time_mono_ns"] for m in metadata])/1e6).round(3).tolist(),
                  ok=not result["errors"])
    print(json.dumps(result, indent=2))
    return int(not result["ok"])


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, OSError, KeyError, ZeroDivisionError, struct.error) as exc:
        sys.exit(f"Invalid evidence: {exc}")
