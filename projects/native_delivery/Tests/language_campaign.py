"""Run and summarize the generated language comparisons, independent of a player build."""
import argparse
import hashlib
import json
from pathlib import Path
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
    return sha.hexdigest()


def language(folder):
    generator, emitter = digest(REPO / "tests/GeneratedPrograms.mjs"), emitter_hash()
    records = {}
    for path in sorted(folder.glob("*.json")):
        data = json.loads(path.read_text())
        require(data["generator"] == generator and data["emitter"] == emitter, f"stale sources in {path}")
        require(path.stem in SUITES and path.stem == data["suite"] and
                data["completed"] == data["count"] > 0 and 0 < data["unique"] <= data["count"] and
                sum(data["families"].values()) == data["count"] and "replay" not in data["families"] and
                not data.get("interrupted"), f"incomplete or invalid suite {path}")
        records[path.stem] = {key: data[key] for key in
                              ("check", "seed", "start", "count", "unique", "families", "exceptions")}
        records[path.stem]["mismatches"] = [case["index"] for case in data["failures"]]
    require(records, "no language reports")
    require(len({r["check"] for r in records.values()}) == 1, "mixed language checker binaries")
    return dict(generator=generator, emitter=emitter, suites=records,
                compared=sum(r["count"] for r in records.values()),
                mismatches=sum(len(r["mismatches"]) for r in records.values()),
                missingSuites=sorted(SUITES.keys() - records.keys()),
                smallerSuites=sorted(s for s, r in records.items() if r["count"] < SUITES[s]))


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
        with (folder / (name+".log")).open("w") as out:
            if subprocess.run(command, cwd=REPO, stdout=out, stderr=subprocess.STDOUT).returncode:
                failed.append(name)
    if failed:
        print("FAIL", failed)
        return 1
    report = language(folder)
    require(not report["missingSuites"] and not report["smallerSuites"] and not report["mismatches"],
            "incomplete campaign or language mismatch")
    print("PASS", report["compared"], "comparisons in", len(report["suites"]), "suites")
    return 0


if __name__ == "__main__":
    sys.exit(main())
