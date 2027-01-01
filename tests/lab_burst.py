#!/usr/bin/env python3
"""Capture consecutive swapchain images from a local Quiver Lab Sight session."""

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import time


def lab(*args):
    return subprocess.check_output(["quiver", "--source", "agent:firefly", "lab", *args],
                                   text=True, timeout=12)


def session(instance):
    if os.environ.get("QUIVER_MACHINE"):
        raise ValueError("run on the Lab host, without a remote tunnel")
    if not re.fullmatch("[A-Za-z0-9_-]+", instance):
        raise ValueError("invalid instance name")
    status = json.loads(lab("sight", instance, "status", "--json"))
    if not status.get("layer") or not status.get("session_dir"):
        raise ValueError("no active Sight layer (launch with sight=on)")
    root = Path("/dev/shm", f"quiver-lab-{os.getuid()}", instance, f"quiver-{os.getuid()}")
    path = Path(status["session_dir"])
    if path.parent != root or not re.fullmatch(r"lab-[\w-]+-r\d+", path.name) or path.resolve() != path:
        raise ValueError(f"unexpected Lab session directory {path}")
    rings = [p for p in path.glob("layer-*.ring") if not p.is_symlink()]
    if not rings:
        raise ValueError("no active layer ring")
    ring = max(rings, key=lambda p: p.stat().st_mtime_ns)
    pid = int(ring.stem.split("-")[1])
    return path, pid, ring, status["layer"]["extent"]


def capture(instance, out, frames):
    path, pid, ring, (width, height) = session(instance)
    size = width * height * 8 * frames
    for disk in [out.parent, path]:
        if shutil.disk_usage(disk).free < size + 128 * 1024 ** 2:
            raise ValueError(f"insufficient free space in {disk}")
    out.mkdir(mode=0o700)
    # Sight requires increasing request IDs within a run.
    number = int(time.time())
    prefix = f"burst-{number}"
    if any(path.glob(f"{prefix}*")):
        raise ValueError("wait one second before another burst")
    request = path / "burst.req"
    line = f"{number} {frames} 1 0 {pid}"
    # Enter through Lab so Quiver can reject a request during a personal view.
    # noclobber also protects another in-progress request.
    lab("exec", instance, "bash", "-c", 'set -Ce; umask 077; echo "$1" > "$2"', "burst", line, str(request))
    try:
        print(f"Requested {frames} presents at {width}x{height}", flush=True)
        deadline = time.monotonic() + 14
        index = path / f"{prefix}.json"
        while not (path / f"{prefix}-{frames-1}.json").exists():
            if index.exists():
                info = json.loads(index.read_text())
                if info.get("frames") != frames:
                    raise ValueError(f"short burst: {info}")
            if time.monotonic() > deadline:
                raise TimeoutError("no complete burst from Sight")
            time.sleep(0.025)
        lab("exec", instance, "true")
        clocks = {"boot_ns": time.clock_gettime_ns(time.CLOCK_BOOTTIME),
                  "monotonic_ns": time.monotonic_ns(), "raw_ns": time.clock_gettime_ns(time.CLOCK_MONOTONIC_RAW)}
        (out / "clocks.json").write_text(json.dumps(clocks))
        files = [ring, index, *(path / f"{prefix}-{i}.{ext}" for i in range(frames) for ext in ("json", "raw"))]
        for src in files:
            if src.is_symlink() or not src.is_file():
                raise ValueError(f"not a capture file: {src}")
            shutil.copyfile(src, out / src.name)
        print(index.read_text().strip())
        for src in files[1:]:
            src.unlink()
    finally:
        if request.is_file() and request.read_text().strip() == line:
            request.unlink()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("instance", help="running Lab instance you control on this machine")
    parser.add_argument("output", type=Path, help="new directory for private pictures and timing records")
    parser.add_argument("--frames", type=int, choices=range(2, 17), default=16)
    args = parser.parse_args()
    capture(args.instance, args.output, args.frames)
