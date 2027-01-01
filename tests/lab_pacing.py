#!/usr/bin/env python3
"""Record final Vulkan timing for a steady Lab interval without capturing pictures."""

import argparse
import json
from pathlib import Path
import statistics
import time

from lab_burst import session


def record(instance, folder, seconds):
    _, _, ring, extent = session(instance)
    folder.mkdir(mode=0o700)
    details = {"extent": extent, "start": time.clock_gettime_ns(time.CLOCK_MONOTONIC_RAW)}
    print(f"Timing {seconds}s, {extent[0]}x{extent[1]}", flush=True)
    # Keep overlapping snapshots for long runs even when a 4096-slot ring wraps.
    # These are layer timings, not game frames. A long run needs ~256 KiB per second.
    first = time.monotonic()
    for i in range(0, seconds + 2, 2):
        time.sleep(max(0, first + min(i, seconds) - time.monotonic()))
        (folder / f"{i:06}.ring").write_bytes(ring.read_bytes())
    details["end"] = time.clock_gettime_ns(time.CLOCK_MONOTONIC_RAW)
    (folder / "window.json").write_text(json.dumps(details))


def report(folder, log=None, mult=None, quality=False, neural=False):
    from mfg_output import read_ring, verify_trace
    from mfg_trace import pacing, parse

    info = json.loads((folder / "window.json").read_text())
    timed = {}
    for path in sorted(folder.glob("*.ring")):
        contents = path.read_bytes()
        for seq, t, result, _ in read_ring(contents, None):
            if info["start"] <= t <= info["end"]:
                timed[(seq, t)] = result
    rows = sorted(timed, key=lambda k: k[1])
    if len(rows) < 3 or any(timed.values()):
        raise ValueError("no sustained successful Vulkan presentation")
    if any(a[0] + 1 != b[0] for a, b in zip(rows, rows[1:])):
        raise ValueError("missed presents, overlapping swapchains or a swapchain reset")
    steps = [(b[1] - a[1]) / 1e6 for a, b in zip(rows, rows[1:])]
    if (rows[0][1] - info["start"] > 5e8 or info["end"] - rows[-1][1] > 5e8):
        raise ValueError("not presenting throughout the sample")
    result = {"extent": info["extent"], "first": rows[0][0], "last": rows[-1][0],
              "duration_s": round((rows[-1][1] - rows[0][1])/1e9, 3),
              "slowest_1pct_fps": round(1000 / statistics.mean(sorted(steps, reverse=True)[:max(1, len(steps)//100)]), 2),
              **pacing(steps)}
    if log is not None:
        lines = log.read_text(errors="replace").splitlines()
        events = parse(lines)
        # Wine QPC and the layer use the same Linux raw monotonic timebase.
        times = [(pair, int(row["qpc"]) * 10**9 // int(row["frequency"]))
                 for pair, group in events.items() for kind, row in group if kind == "real"]
        active = [pair for pair, t in times if info["start"] <= t < info["end"]]
        # One partially observed group at either end is possible.
        if not active or abs(len(active) * mult - len(rows)) > 2 * mult:
            raise ValueError("DXGI and Vulkan counts disagree in this window")
        result["trace"] = verify_trace(lines, events, min(active), max(active), mult, info["extent"],
                                       quality, neural)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--record", metavar="INSTANCE", help="on the Lab host, record instead of analyzing")
    parser.add_argument("--seconds", type=int, default=30)
    logs = parser.add_mutually_exclusive_group()
    logs.add_argument("--dlaa-log", type=Path)
    logs.add_argument("--quality-log", type=Path, help="4K Quality K trace")
    parser.add_argument("--neural", action="store_true", help="also check neural rendering per eye")
    parser.add_argument("--multiplier", type=int, choices=range(2, 7))
    args = parser.parse_args()
    log = args.dlaa_log or args.quality_log
    if bool(log) != bool(args.multiplier) or (args.record and log) or (args.neural and not log):
        parser.error("use --dlaa-log or --quality-log with --multiplier and optionally --neural only for analysis")
    if args.record:
        if not 1 <= args.seconds <= 3600:
            parser.error("seconds must be between 1 and 3600")
        record(args.record, args.folder, args.seconds)
    else:
        print(json.dumps(report(args.folder, log, args.multiplier, bool(args.quality_log), args.neural), indent=2))
