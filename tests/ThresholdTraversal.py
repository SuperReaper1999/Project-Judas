"""Compare test harness logs from two packaged Threshold traversal runs."""
import math
from pathlib import Path
import sys


def trajectory(filename):
    lines = Path(filename).read_text().splitlines()
    if not any("ADVANCE Scenes/chamber01.judas" in line for line in lines):
        raise ValueError(f"{filename}: missing chamber advance")
    rows = []
    for line in lines:
        fields = line.split(",")
        if not fields[0].isdigit():
            continue
        row = tuple(map(float, fields[2:14]))
        if int(fields[0]) != len(rows) or len(row) != 12 or not all(map(math.isfinite, row)):
            raise ValueError(f"{filename}: malformed sample at {len(rows)}")
        rows.append(row)
    if len(rows) != 960:
        raise ValueError(f"{filename}: expected 960 samples, got {len(rows)}")
    if not (rows[253][0] < -3 and rows[254][0] > 10 and rows[254][2] > 7):
        raise ValueError(f"{filename}: missing portal traversal at 254")
    if not (rows[895][0] > 21 and rows[896][0] < -8):
        raise ValueError(f"{filename}: missing chamber change at 896")
    return rows


if __name__ == "__main__":
    reference, candidate = map(trajectory, sys.argv[1:])
    for frame, (a, b) in enumerate(zip(reference, candidate)):
        if a != b:
            raise SystemExit(f"Player divergence at frame {frame}: {a} vs {b}")
    print("PASS 960 matching player samples, portal 254, Test 01 at 896")
