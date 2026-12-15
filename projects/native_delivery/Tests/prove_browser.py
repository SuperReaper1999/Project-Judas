"""Desktop Browser Player Lab export parity, including its unmodified derived controller."""
import json
import re
from pathlib import Path
import sys
import shutil
from tempfile import mkdtemp
from player_trace import require, run_trace


def probes(path):
    text = path.read_text()
    def observations(section):
        return [json.loads(line.split("PLAYER_PROBE ", 1)[1]) for line in section.splitlines()
                if line.startswith("JS: PLAYER_PROBE ")]

    if path.name != "start.log":
        # Frame zero runs on the fresh scene. The load worker may then take
        # enough zero-clock UI frames to log one or more fresh-controller
        # probes. Account for these BEFORE the service boundary, never by
        # trimming a prefix of the restored controller's sequence.
        boundary = re.search(r"^\[TestHarness\] service save ready after (\d+) wait frames at frame 0$",
                             text, re.MULTILINE)
        require(boundary, "missing load completion boundary")
        waiting = observations(text[:boundary.start()])
        expected = list(range(5, int(boundary[1]) + 2, 5))
        require([p["sequence"] for p in waiting] == expected, "unexpected pre-restore callbacks")
        samples = observations(text[boundary.end():])
        require([p["sequence"] for p in samples] == list(range(5, 55, 5)) + list(range(5, 40, 5)),
                "unexpected restore/reset callback sequence")
        require(all(p["restored"] and not p["busy"] for p in samples[:10]) and
                all(not p["restored"] and not p["busy"] for p in samples[10:]),
                "unexpected restored or reset controller state")
        fresh = samples[10]
        for p in waiting:
            require(abs(p["state"]["time"] - 1 / 60) < 1e-6, "simulation advanced during load wait")
            expected_state = {**fresh["state"], "time": p["state"]["time"]}
            require(p == {**fresh, "sequence": p["sequence"], "state": expected_state, "busy": True},
                    "unexpected controller change while loading")
        return samples
    samples = observations(text)
    # WAIT_SERVICES uses zero-clock UI frames. The save worker can finish
    # between any two of them. Account for every callback using the actual
    # wait length, then compare the same simulated frames across processes.
    matched = re.search(r"service save ready after (\d+) wait frames at frame 109", text)
    require(matched, "missing save completion boundary")
    waits = int(matched[1])
    expected = list(range(5, 111 + waits, 5))
    require([p["sequence"] for p in samples] == expected, "unexpected gameplay or wait callback sequence")
    gameplay, waiting = samples[:22], samples[22:]
    last = gameplay[-1]
    for p in waiting:
        elapsed = p["state"]["time"] - last["state"]["time"]
        require(abs(elapsed - 1 / 60) < 1e-6, "simulation advanced during the disk wait")
        expected_state = {**last["state"], "time": p["state"]["time"]}
        require(p == {**last, "sequence": p["sequence"], "state": expected_state, "busy": True},
                "unexpected controller change while saving")
    return gameplay


def reload_and_reset(launcher, root, reference=None):
    return run_trace(launcher, root, reference, "load", 13, 90, f"""
LOAD_SLOT test-browser 0
WAIT_SERVICES save 30000 0
SCREENSHOT 11 {root}/loaded.png
AXIS move_x -1 13 41
RELOAD_SCENE 54
WAIT_SERVICES scene 30000 54
SCREENSHOT 75 {root}/reset.png
""")


def cross_load(parent, launcher, donor, native, same_backend):
    root = Path(mkdtemp(prefix="cross-native-" if native else "cross-source-", dir=parent))
    print(root, flush=True)
    saves = list((donor / "user").rglob("test-browser.save"))
    require(len(saves) == 1, "expected one isolated browser lab slot")
    dest = root / saves[0].relative_to(donor)
    dest.parent.mkdir(parents=True)
    shutil.copyfile(saves[0], dest)
    reload_and_reset(launcher, root, None if native else same_backend)
    require(probes(root / "load.log") == probes(same_backend / "load.log"), "different cross-runtime observations")
    expected = [line for line in (same_backend / "load.log").read_text().splitlines() if line.split(",")[0].isdigit()]
    actual = [line for line in (root / "load.log").read_text().splitlines() if line.split(",")[0].isdigit()]
    require(expected == actual, "different cross-runtime trajectory")
    for name in ("loaded.png", "reset.png"):
        require((root / name).read_bytes() == (same_backend / name).read_bytes(), "different cross-runtime " + name)


def play(parent, launcher, reference=None):
    root = Path(mkdtemp(prefix="browser-source-" if reference else "browser-native-", dir=parent))
    print(root, flush=True)
    start = run_trace(launcher, root, reference, "start", 13, 110, f"""
AXIS move_y 1 5 80
ACTION jump 1 16 17
ACTION view_toggle 1 32 33
AXIS look_stick_x .25 40 70
SCREENSHOT 12 {root}/first.png
SCREENSHOT 52 {root}/third.png
SAVE_SLOT test-browser 109
WAIT_SERVICES save 30000 109
""")
    loaded = reload_and_reset(launcher, root, reference)
    require(start[37][1] > start[12][1] and start[65][2] < start[12][2], "no jump or movement")
    require(loaded[75][2] == start[0][2], "reset failed")
    before, after = [probes(root / name) for name in ("start.log", "load.log")]
    require(before and after, "missing derived controller observations")
    require(not before[0]["state"]["thirdPerson"] and before[-1]["state"]["thirdPerson"], "view toggle")
    require(before[-1]["state"]["yaw"] != 0, "no camera rotation")
    require(after[0]["restored"] and after[0]["state"]["thirdPerson"] and
            after[0]["state"]["time"] > before[-1]["state"]["time"], "missing saved controller state")
    require(not after[-1]["restored"] and not after[-1]["state"]["thirdPerson"], "fresh controller defaults")
    if reference:
        for filename, actual in (("start.log", before), ("load.log", after)):
            expected = probes(reference / filename)
            require(len(expected) == len(actual), f"{filename} callback count")
            for i, (left, right) in enumerate(zip(actual, expected)):
                require(left == right, f"{filename} observation {i} differs, {left} vs {right}")
        for name in ("first.png", "third.png", "loaded.png", "reset.png"):
            require((root / name).read_bytes() == (reference / name).read_bytes(), name + " differs")
        print(f"PASS 200 matching frames, {len(before)+len(after)} gameplay probes and four matching images")
    return root


if __name__ == "__main__":
    evidence, strict, source = [Path(p).resolve() for p in sys.argv[1:]]
    native_run = play(evidence, strict)
    source_run = play(evidence, source, native_run)
    cross_load(evidence, strict, source_run, True, native_run)
    cross_load(evidence, source, native_run, False, source_run)
    print("PASS two-way slot interchange, 90 matching frames in each direction")
