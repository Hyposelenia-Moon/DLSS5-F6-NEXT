# SPDX-License-Identifier: GPL-3.0-or-later
"""Summarize one F6 PID's observed CPU order. Never infer GPU completion."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re

PATTERN = re.compile(r"F6 HDR calls pid=(\d+) frame=(\d+) generation=(\d+) events=([A-Za-z0-9_,]+)")
PROGRAMS = {"Bloom", "LUT2", "LUT1", "LUT0", "UI", "Video"}
EVENTS = PROGRAMS | {"BeforeSR", "MarkerA", "MarkerB", "SR", "SR_OK"}


def inspect(lines, pid):
    previous = 0
    counts = Counter()
    frames = []
    issues = []
    for line in lines:
        if "F6 HDR calls pid=" not in line:
            continue
        match = PATTERN.search(line)
        if not match:
            issues.append("malformed trace")
            continue
        process, frame, generation = map(int, match.groups()[:3])
        if process != pid:
            continue
        events = match[4].split(",")
        if frame <= previous or not generation:
            issues.append(f"{frame}: invalid frame or generation")
        previous = frame
        marker = False
        pending = False
        for event in events:
            if event not in EVENTS:
                issues.append(f"{frame}: {event}")
            if event in {"MarkerA", "MarkerB"}:
                marker = True
            if event == "Video" and not marker:
                issues.append(f"{frame}: video without same-frame marker")
            if event in {"SR", "SR_OK"}:
                if (event == "SR") == pending:
                    issues.append(f"{frame}: invalid SR pair")
                pending = event == "SR"
        if pending:
            issues.append(f"{frame}: incomplete SR")
        counts.update(events)
        frames.append(dict(frame=frame, generation=generation, events=events))
    if not frames:
        issues.append("no trace for this PID")
    missing = sorted((PROGRAMS | {"SR_OK"}) - counts.keys())
    return dict(pid=pid, kind="CPU calls only", counts=counts, issues=issues,
                missingAcrossCapture=missing, frames=frames)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--pid", type=int, required=True)
    args = parser.parse_args()
    with args.log.open(encoding="utf-8-sig", errors="replace") as source:
        report = inspect(source, args.pid)
    print(json.dumps(report, indent=2))
    raise SystemExit(2 if report["issues"] or report["missingAcrossCapture"] else 0)
