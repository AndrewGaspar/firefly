#!/usr/bin/env python3
"""Compare native depth-resource transitions in one or more depth census TSVs."""

import argparse
import collections
import csv
from pathlib import Path


def summarize(path):
    pending = collections.defaultdict(list)
    resources = {}
    events = collections.defaultdict(list)
    queues = collections.Counter()
    labels = set()
    presents = 0
    count = 0
    with path.open() as stream:
        for row in csv.DictReader(stream, delimiter="\t"):
            count += 1
            kind, address, command = row["event"], row["resource"], row["list"]
            if kind == "present":
                presents += 1
            elif kind == "submit":
                queues[address] += 1
                for op in pending.pop(command, []):
                    events[op["resource"]].append((presents, address, op))
            else:
                resources.setdefault(address, row)
                if kind == "dlss":
                    labels.add(address)
                pending[command].append(row)
    print(f"{path}  presents={presents}  events={count}  unsubmitted={sum(map(len, pending.values()))}")
    print("  queues", ", ".join(f"{q[-8:]} ({n} lists)" for q, n in queues.most_common()))
    for address, row in resources.items():
        details = events[address]
        print(f"  {address[-8:]} {row['w']}×{row['h']} format={row['format']} flags={row['flags']}"
              f" events={len(details)}" + (" DLSS depth" if address in labels else ""))
        by_frame = collections.defaultdict(list)
        for frame, queue, op in details:
            kind = op["event"]
            sub = op["subresource"]
            if kind in {"read", "write"}:
                token = f"{kind}({op['peer'][-8:]})"
            elif kind == "dlss":
                token = kind
            else:
                token = f"{op['before']}→{op['after']}"
                if kind != "barrier":
                    token = kind + "(" + token + ")"
            if sub not in {"0", "ffffffff"}:
                token += "[" + sub + "]"
            by_frame[(frame, queue)].append(token)
        for (frame, queue), actions in by_frame.items():
            print(f"    {frame} {queue[-8:]}  " + " ".join(actions))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("traces", nargs="+", type=Path)
    for trace in parser.parse_args().traces:
        summarize(trace)
