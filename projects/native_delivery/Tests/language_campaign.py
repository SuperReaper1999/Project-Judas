"""Run and summarize the generated language comparisons, independent of a player build."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

from compiled_matrix import REPO, digest
from player_trace import require

SUITES = json.loads((REPO / "tests/GeneratedSuites.json").read_text())


def emitter_hash():
    sha = hashlib.sha256()
    for path in sorted((REPO / "scripts").glob("*.mjs")):
        if path.name.startswith("native_") or path.name in ("typescript_tooling.mjs", "compiled_differential.mjs"):
            sha.update((path.name + "\0").encode())
            sha.update(path.read_bytes())
    for name in ("GeneratedReference.mjs", "GeneratedObservations.json"):
        sha.update((REPO / "tests" / name).read_bytes())
    return sha.hexdigest()


PAIRED_FAMILIES = {"descriptors": "proxyReceiver", "receivers": "propertyKeyOrder"}


def paired_outcomes(family, item):
    """Expected native and migration VM results, each a JSON-encoded JS string."""
    def encode(values):
        return json.dumps(json.dumps(values, separators=(",", ":")))

    if family == "propertyKeyOrder":
        marker = item.get("marker")
        require(len(item) == 1 and type(marker) is int and 0 <= marker <= 0xffffffff,
                "invalid property key marker")
        return (encode([marker, "TypeError", marker, "TypeError", False]),
                encode([marker, "TypeError", "TypeError", False]))
    first, length = item.get("first"), item.get("length")
    require(family == "proxyReceiver" and len(item) == 2 and type(first) is int and
            0 <= first <= 0xffffffff and type(length) is int and 0 <= length <= 4,
            "invalid forwarded descriptor inputs")
    items = [first, 5, 6, "@undefined"][:length]
    events = [["get", "length"], ["define", "length", ["value"]], "size", "size"]
    return encode([True, items, events]), encode(["TypeError", items, events])


def paired_writes(data):
    """Retain each exact, intentionally different VM result as a separate count."""
    rows = data.get("separateContracts", [])
    family = PAIRED_FAMILIES.get(data["suite"])
    count = data["families"].get(family, 0)
    failed = {r["index"] for r in data["failures"]}
    failures = sum(1 for r in data["failures"] if family and r.get("family") == family)
    require(len(rows) + failures == count and
            all(name == family or name not in data["families"] for name in PAIRED_FAMILIES.values()),
            "missing or unexpected separate contracts")
    indices = []
    for row in rows:
        answers = paired_outcomes(family, row["input"])
        if data.get("referenceEngine") == "v8":
            answers = (answers[0], answers[0])
        require(row["family"] == family and re.fullmatch("[a-f0-9]{64}", row["sourceHash"]) and
                (row["native"], row["reference"]) == answers,
                f"unexpected {family} observation")
        index = row["index"]
        require(type(index) is int and index not in failed and
                data["start"] <= index < data["start"] + data["count"] and
                (not indices or indices[-1] < index), "out-of-order or duplicate paired result")
        if "observations" in data:
            offset = index - data["start"]
            require(offset < len(data["observations"]) and
                    all(row[k] == data["observations"][offset].get(k)
                        for k in ("index", "reference", "native", "sourceHash")),
                    "inconsistent paired raw observations")
        indices.append(index)
    return indices


def language(folder):
    generator, emitter = digest(REPO / "tests/GeneratedPrograms.mjs"), emitter_hash()
    records, missing_controls = {}, []
    for path in sorted(folder.glob("*.json")):
        data = json.loads(path.read_text())
        require(data["generator"] == generator and data["emitter"] == emitter, f"stale sources in {path}")
        require(path.stem in SUITES and path.stem == data["suite"] and
                re.fullmatch("[a-f0-9]{64}", data["check"]) and
                all(type(n) is int and n > 0 for n in data["families"].values()) and
                data["completed"] == data["count"] > 0 and 0 < data["unique"] <= data["count"] and
                sum(data["families"].values()) == data["count"] and "replay" not in data["families"] and
                not data.get("interrupted"), f"incomplete or invalid suite {path}")
        records[path.stem] = {key: data[key] for key in
                              ("check", "seed", "start", "count", "unique", "families", "exceptions")}
        indices = data.get("recorded")
        require(data.get("referenceEngine") == "v8" and data.get("v8") and isinstance(indices, list)
                and all(type(i) is int and data["start"] <= i < data["start"] + data["count"] for i in indices)
                and indices == sorted(set(indices)), f"invalid reference provenance in {path}")
        records[path.stem].update(v8=data["v8"], recorded=len(indices))
        records[path.stem]["mismatches"] = [case["index"] for case in data["failures"]]
        records[path.stem]["separateContracts"] = paired_writes(data)
        if path.stem in PAIRED_FAMILIES and not records[path.stem]["separateContracts"]:
            missing_controls.append(path.stem)
        if path.stem in ("async", "core"):
            control = data.get("negativeControl", {})
            if not (0 < control.get("bytesAfter",0) < control.get("bytesBefore",0)
                    and data.get("recordingControl") is True and data.get("compileControl")==-2
                    and (path.stem!="async" or data.get("unsettledControl")==-3)):
                missing_controls.append(path.stem)
    require(records, "no language reports")
    require(len({r["check"] for r in records.values()}) == 1, "mixed language checker binaries")
    require(len({r["seed"] for r in records.values()}) == 1, "mixed language campaign seeds")
    compared = sum(r["count"] for r in records.values())
    mismatches = sum(len(r["mismatches"]) for r in records.values())
    separate = sum(len(r["separateContracts"]) for r in records.values())
    return dict(generator=generator, emitter=emitter, suites=records, compared=compared,
                matched=compared-mismatches-separate, mismatches=mismatches, separateContracts=separate,
                missingSuites=sorted(SUITES.keys() - records.keys()),
                missingControls=missing_controls,
                smallerSuites=sorted(s for s, r in records.items() if r["unique"] < SUITES[s]))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checker", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--seed", type=int, default=14122026)
    args = parser.parse_args()
    folder = args.output.resolve()
    folder.mkdir(parents=True)
    failed = []
    for name, count in SUITES.items():
        print("CHECK", name, count, flush=True)
        batch = 16 if name in ("typed", "arrays", "async", "patterns") else 64
        command = ["node", "scripts/compiled_differential.mjs", args.checker.resolve(), "--seed", str(args.seed),
                   "--suite", name, "--count", str(count), "--batch", str(batch), "--report", folder / (name+".json")]
        if name in ("core", "async"):
            command.append("--self-test")
        if name == "async" or name in PAIRED_FAMILIES:
            command.append("--observations")
        with (folder / (name+".log")).open("w") as out:
            if subprocess.run(command, cwd=REPO, stdout=out, stderr=subprocess.STDOUT).returncode:
                failed.append(name)
    if failed:
        print("FAIL", failed)
        return 1
    report = language(folder)
    require(not report["missingSuites"] and not report["smallerSuites"] and
            not report["missingControls"] and not report["mismatches"],
            "incomplete campaign or language mismatch")
    print("PASS", report["matched"], "matching programs and", report["separateContracts"],
          "separate contracts in", len(report["suites"]), "suites")
    return 0


if __name__ == "__main__":
    sys.exit(main())
