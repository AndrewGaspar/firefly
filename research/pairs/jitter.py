#!/usr/bin/env python3
"""Compare scene jitter, guide motion and real-frame stability in a fixed-camera lab interval."""
import argparse
import json
from pathlib import Path
import re
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tests"))
from mfg_output import decode, link_trace, luminance


def distribution(values):
    return np.percentile(values, [5, 50, 95], axis=0).round(6).tolist()


def check(lines, first, last, width, height):
    camera, samples, motion, poses = {}, {}, {}, []
    scale = np.array([width / 2, -height / 2])
    for line in lines:
        if not any(tag in line for tag in ("pair-camera ", "SL eye ", "FG motion ")):
            continue
        row = dict(re.findall(r"(\w+)=([^\s]+)", line))
        pair, eye, number = (int(row[key]) for key in ("pair", "eye", "frame"))
        if not first <= pair <= last:
            continue
        key = (pair, eye, number)
        if "pair-camera " in line:
            camera[key] = scale * (float(row["p20"]) - float(row["shift"]), float(row["p21"]))
            poses.append(np.fromstring(row["center"] + "," + row["axis"], sep=","))
        elif "SL eye " in line:
            samples[key] = np.fromstring(row["jitter"], sep=",")
        else:
            if not int(row["valid"]):
                raise ValueError("empty guide readback")
            motion[key] = np.array([*np.fromstring(row["mean"], sep=","), float(row["abs"])])
    if not camera or samples.keys() != camera.keys() or not motion.keys() <= camera.keys():
        raise ValueError("need matching CPU camera and Streamline records")
    jitter = np.array(list(samples.values()))
    error = np.array([np.abs(samples[k] - v) for k, v in camera.items()])
    skew = [np.abs(v - samples[p, 1, n + 1]) for (p, eye, n), v in samples.items() if eye == 0]
    if not skew or len(skew) * 2 != len(samples) or len(skew) != last - first + 1:
        raise ValueError("incomplete pairs")
    if np.max(error) > 1e-4 or np.max(skew) > 1e-5:
        raise ValueError("projection and Streamline disagree, or render extent changed")
    result = {"pairs": len(skew), "max_jitter_error_px": float(np.max(error)),
              "max_pose_range": float(np.ptp(poses, axis=0).max()),
              "max_eye_skew_px": float(np.max(skew)), "jitter_mean_px": jitter.mean(0).round(6).tolist(),
              "jitter_p05_50_95_px": distribution(jitter)}
    if motion:
        result["guide_samples"] = len(motion)
        result["guide_mean_L1_p05_50_95_px"] = distribution([v[2] for v in motion.values()])
        diffs = [np.abs(v[:2] - motion[p, 1, n + 1][:2])
                 for (p, eye, n), v in motion.items() if eye == 0 and (p, 1, n + 1) in motion]
        result["guide_pairs"] = len(diffs)
        if diffs:
            result["guide_mean_xy_diff_p05_50_95_px"] = distribution(diffs)
    return result


def static_burst(folder, lines, first, last):
    # Measure each displayed eye independently. Exclude generated frames
    # and the lab marker. This is a temporal metric, not a sharpness test.
    files = sorted(folder.glob("burst-*-*.raw"), key=lambda p: int(p.stem.rsplit("-", 1)[1]))
    real = []
    records, marks, metadata = [], [], []
    for path in files:
        meta = json.loads(path.with_suffix(".json").read_text())
        eyes = luminance(path, meta)
        pair, index = decode(eyes)
        metadata.append(meta)
        marks.append((pair, index))
        if index:
            continue
        if records and (pair - records[-1]) % 256 != 1:
            raise ValueError("missing or repeated real pair")
        records.append(pair)
        real.append(eyes)
    if len(real) < 4:
        raise ValueError("need at least four successive marked real pairs")
    trace = link_trace(lines, marks, metadata, 2)
    if not first <= trace["first"] <= trace["last"] <= last:
        raise ValueError("burst falls outside analysis interval")
    result = {"real_pairs": len(real), "first": trace["first"], "last": trace["last"]}
    for n, name in enumerate(("left", "right")):
        stack = np.stack([pair[n][16:-16, 16:-16] for pair in real])
        mean = stack.mean(0)
        # Static fine edges reveal shimmer. Also report edge contrast so
        # blur is not mistaken for improved temporal stability.
        grad = np.abs(np.diff(mean, axis=1))
        edges = grad > 8
        if not np.any(edges):
            raise ValueError("no horizontal detail in burst")
        residual = np.std(stack, axis=0)
        result[name] = {"mean_std": round(float(residual.mean()), 5),
                        "edge_std": round(float(residual[:, :-1][edges].mean()), 5),
                        "edge_fraction": round(float(edges.mean()), 6),
                        "mean_abs_gradient": round(float(grad.mean()), 5)}
    return result


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("log", type=Path)
    p.add_argument("--first", required=True, type=int)
    p.add_argument("--last", required=True, type=int)
    p.add_argument("--width", required=True, type=int)
    p.add_argument("--height", required=True, type=int)
    p.add_argument("--burst", type=Path, help="marked 2× DLAA Sight capture inside this static interval")
    args = p.parse_args()
    with args.log.open(errors="replace") as lines:
        report = check(lines, args.first, args.last, args.width, args.height)
    if args.burst:
        if report["max_pose_range"] > 1e-5:
            raise ValueError("select a stationary camera interval for the burst")
        lines = args.log.read_text(errors="replace").splitlines()
        report["static_burst"] = static_burst(args.burst, lines, args.first, args.last)
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
