#!/usr/bin/env python3
"""Check camera propagation from firefly-camera.csv. Accepts a file or stdin."""

import collections
import csv
import math
import sys


def summarize(source):
    frames = collections.defaultdict(dict)
    counts = collections.Counter()
    duplicates = collections.Counter()
    for row in csv.DictReader(source):
        if not row.get("v31"):
            continue  # partially flushed final row
        frame = int(row["frame"])
        key = row["event"], int(row["slot"])
        counts[key + (row["caller"],)] += 1
        if key in frames[frame]:
            duplicates[key] += 1
        frames[frame][key] = row
    if not frames:
        raise SystemExit("No complete samples")
    for name, count in sorted(counts.items()):
        print(*name, count)
    print("duplicate events per frame", dict(duplicates))
    errors = collections.defaultdict(list)
    print("threads", len({row["thread"] for rows in frames.values() for row in rows.values()}))

    def projection(row):
        return [float(row[k]) for k in ("p00", "p11", "p20", "p21", "p22", "p23", "p32")]

    def position(row):
        return [float(row[k]) for k in "xyz"]

    for number, rows in frames.items():
        current = rows.get(("prepared", 0))
        if not current:
            continue
        if src := rows.get(("set", 0)):
            errors["jitter"].append(math.dist(projection(src)[2:4], projection(current)[2:4]))
        for slot in (0, 1):
            camera = rows.get(("prepared", slot))
            original = rows.get(("set", slot))
            if camera and original:
                delta = int(original["mm"]) * 0.001
                expected = [float(original[axis]) + delta * float(original["r" + axis])
                            for axis in "xyz"]
                errors[f"offset {slot} ({original['mm']})"].append(
                    math.dist(expected, position(camera)))
            previous = rows.get(("previous", slot))
            last = frames.get(number - 1, {}).get(("prepared", slot))
            if previous and last:
                errors[f"previous {slot}"].append(math.dist(position(previous), position(last)))
                errors[f"previous projection {slot}"].append(
                    math.dist(projection(previous), projection(last)))
        if constants := rows.get(("constants", 0)):
            errors["shader camera"].append(math.dist(position(constants), position(current)))
            errors["shader projection"].append(math.dist(projection(constants), projection(current)))
    for name, values in sorted(errors.items()):
        outside = sum(x > 0.0001 for x in values)
        print(f"{name}: {len(values)} samples, {outside} above tolerance, max {max(values):.8g}")


if __name__ == "__main__":
    summarize(open(sys.argv[1], newline="") if len(sys.argv) > 1 else sys.stdin)
