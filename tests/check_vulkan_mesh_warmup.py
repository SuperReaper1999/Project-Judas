"""Check a traced player run that exercises both standard mesh layouts."""

import re
import sys
from pathlib import Path


def check(log):
    builds = set()
    hits = set()
    for line in log.splitlines():
        if "[Vulkan validation]" in line or "graphics pipeline creation failed" in line:
            raise ValueError(line)
        key = re.search(r"program=(\d+) vertex=(\d+)", line)
        if not key:
            continue
        if "[Vulkan pipeline]" in line:
            builds.add(key.groups())
        if "[Vulkan warm hit]" in line:
            if key.groups() not in builds:
                raise ValueError("missing compilation trace before " + line)
            hits.add(key.groups())
    if len({program for program, _ in hits}) < 2 or len({layout for _, layout in hits}) < 2:
        raise ValueError(f"expected both general and instanced mesh hits, saw {sorted(hits)}")
    if "[Vulkan trace] shader programs:" not in log:
        raise ValueError("missing shutdown summary")


if __name__ == "__main__":
    for path in sys.argv[1:]:
        check(Path(path).read_text())
        print(f"{path}: both Vulkan mesh pipelines reused")
    if len(sys.argv) == 1:
        sys.exit("usage: check_vulkan_mesh_warmup.py TRACE_LOG ...")
