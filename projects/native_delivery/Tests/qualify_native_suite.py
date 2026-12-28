"""Qualify the registered prealpha suite against a source native desktop build.

Run under tools/workspace_storage.py. CTest and prealpha_validate.py still own
scheduling, timeouts, identities and verdicts. Group by executable so that the
many statically linked tests need not all fit on disk at once.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shlex
import subprocess
import xml.etree.ElementTree as ET

from audit_desktop import REPO, audit_archive, audit_binary, check, graph, inspect, require


def plan(build, routine=False):
    cache = (build / "CMakeCache.txt").read_text().splitlines()
    for line in ("JUDAS_INCLUDE_KNOWN_FAILURES:BOOL=OFF", "JUDAS_ENABLE_VALIDATION:BOOL=ON",
                 f"CMAKE_HOME_DIRECTORY:INTERNAL={REPO}"):
        require(line in cache, "Expected " + line)
    graph(build, json.loads((REPO / "packaging/sdk-inventory.json").read_text())["tools"])
    commands = inspect("ninja", "-C", build, "-t", "commands", "judas_prealpha_tests")
    check("prealpha graph", commands)
    entries = json.loads((REPO / "tools/validation/suites.json").read_text())["tests"]
    cases = {"prealpha." + e["name"]: e["target"] for e in entries if not e.get("manual")}
    targets = set(cases.values())
    links = {}
    for line in commands.splitlines():
        if " -o judas" not in line:
            continue
        args = shlex.split(line)
        target = args[args.index("-o") + 1]
        if target in targets:
            require(target not in links, "Duplicate link for " + target)
            require(("libjudas_native_engine.a" in args) ==
                    any(a.endswith("/DesktopHost.cpp.o") for a in args), "Partial engine link for " + target)
            links[target] = line
    require(links.keys() == targets and targets, f"Missing test links: {targets - links.keys()}")
    probes = {t for t, line in links.items() if "JudasBindingProbes.cpp.o" in line}
    require(probes == {cases["prealpha.utility-ai-script"], cases["prealpha.ai-reservation-script"]},
            f"Unexpected private binding probe links: {probes}")
    for entry in entries:
        if "scripting" in entry["groups"] and not entry.get("manual"):
            require("libjudas_native_engine.a" in links[entry["target"]], "Missing native engine in " + entry["name"])
    registered = json.loads(inspect("ctest", "--test-dir", build, "-L", "^prealpha$",
                                    "--show-only=json-v1"))["tests"]
    names = [t["name"] for t in registered]
    require(len(set(names)) == len(names) and cases.keys() <= set(names), "Incomplete CTest registration")
    # This gate independently checks the full list of tooling cases as well.
    require("prealpha.gate-registration" in names, "Missing registration checks")
    for test in registered:
        if test["name"] not in cases:
            require("unittest" in test["command"], "Unexpected case " + test["name"])
            cases[test["name"]] = None
    if routine:
        selected = {test["name"] for test in registered if any(
            p["name"] == "LABELS" and "routine" in p["value"] for p in test["properties"])}
        expected = set(cases) - {"prealpha." + e["name"] for e in entries if e.get("releaseOnly")}
        require(expected == selected, f"Routine registration disagrees with manifest: {expected ^ selected}")
        cases = {name: target for name, target in cases.items() if name in selected}
        links = {name: line for name, line in links.items() if name in cases.values()}
    return cases, links


def groups(cases, size):
    require(size > 0, "Batch size must be positive")
    targets = list(dict.fromkeys(t for t in cases.values() if t))
    for i in range(0, len(targets), size):
        batch = targets[i:i+size]
        yield batch, [name for name, target in cases.items() if target in batch]
    yield [], [name for name, target in cases.items() if not target]


def fingerprint(path):
    stat = path.lstat()
    require(not path.is_symlink() and path.is_file() and stat.st_nlink == 1,
            "Expected an unaliased test executable: " + str(path))
    with path.open("rb") as binary:
        return stat.st_dev, stat.st_ino, hashlib.file_digest(binary, "sha256").hexdigest()


def record(xml, names, cases, binaries, source):
    tests = ET.parse(xml).findall("testcase")
    require(sorted(t.get("name") for t in tests) == sorted(names), f"CTest selection changed in {xml}")
    results = {}
    for test in tests:
        name = test.get("name")
        ok = test.get("status") == "run" and not any(test.find(k) is not None for k in ("skipped", "failure", "error"))
        row = {"passed": ok, "seconds": float(test.get("time", "0"))}
        if target := cases[name]:
            row["target"] = target
            receipts = [Path(s) for s in test.findtext("system-out", "").splitlines() if s.endswith("/RESULTS.json")]
            if len(receipts) == 1:
                row["receipt"] = str(receipts[0].relative_to(REPO))
            if ok:
                require("receipt" in row, "Missing receipt for " + name)
                result = json.loads(receipts[0].read_text())
                item, = result["tests"]
                require(result["passed"] and "prealpha." + item["name"] == name and item["buildIdentity"] == source and
                        result["expectedSourceIdentity"]["source_fingerprint"] == source["source_fingerprint"] and
                        item["binarySha256"] == binaries[target] == item["binarySha256After"],
                        "Mismatched receipt for " + name)
        results[name] = row
    return results


def run(build, output, size, jobs, temporary=True, routine=False):
    cases, links = plan(build, routine=True) if routine else plan(build)
    identity = build / "judas-build-info-Release.json"
    source = json.loads(identity.read_text())
    output.mkdir(parents=True, exist_ok=False)
    (output / "links.json").write_text(json.dumps(links, indent=2) + "\n")
    binaries, results = {}, {}
    summary = {"source": source, "registered": len(cases), "binaries": binaries, "tests": results, "passed": False}
    report = output / "results.json"
    report.write_text(json.dumps(summary, indent=2) + "\n")
    print(f'{len(cases)} tests across {len(links)} links, {source["build_id"]}', flush=True)
    require(all(re.fullmatch(r"judas_\w+_tests", t) for t in links), "Unexpected target name")
    original = {t for t in links if (build / t).exists() or (build / t).is_symlink()}
    for i, (targets, names) in enumerate(groups(cases, size)):
        print(f"Batch {i}, {len(results)}/{len(cases)} complete", flush=True)
        owned = {}
        if targets:
            for t in targets:
                require(not (build / t).is_symlink(), "Refusing a symlink: " + t)
                if (build / t).exists():
                    original.add(t)
            subprocess.run(["cmake", "--build", build, "--parallel", str(jobs), "--target", *targets], check=True)
            if any("libjudas_native_engine.a" in links[t] for t in targets):
                audit_archive(build)
            for t in targets:
                path = build / t
                stamp = fingerprint(path)
                audit_binary(path, host="libjudas_native_engine.a" in links[t])
                binaries[t] = stamp[2]
                if temporary and t not in original:
                    owned[path] = stamp
        require(json.loads(identity.read_text()) == source, "Build identity changed during qualification")
        xml = output / f"batch-{i:03}.xml"
        pattern = "^(" + "|".join(map(re.escape, names)) + ")$"
        code = subprocess.run(["ctest", "--test-dir", build, "-L", "^prealpha$", "-R", pattern, "--no-tests=error",
                               "-j", str(jobs), "--output-on-failure", "--output-junit", xml]).returncode
        batch = record(xml, names, cases, binaries, source)
        require((code == 0) == all(t["passed"] for t in batch.values()), "CTest exit disagrees with JUnit")
        results.update(batch)
        report.write_text(json.dumps(summary, indent=2) + "\n")
        for path, stamp in owned.items():
            require(fingerprint(path) == stamp, "Test binary changed: " + str(path))
            path.unlink()
    summary["passed"] = results.keys() == cases.keys() and all(t["passed"] for t in results.values())
    report.write_text(json.dumps(summary, indent=2) + "\n")
    failures = [name for name, t in results.items() if not t["passed"]]
    print(f"{len(results)-len(failures)}/{len(cases)} passed", *failures, flush=True)
    return summary["passed"]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("output", type=Path, help="New evidence directory")
    parser.add_argument("--batch-size", type=int, default=4)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--routine", action="store_true", help="Run the exact routine CTest selection")
    retention = parser.add_mutually_exclusive_group()
    retention.add_argument("--temporary-binaries", action="store_true", default=True,
                           help="Remove only newly linked test executables after verification (default)")
    retention.add_argument("--keep-binaries", dest="temporary_binaries", action="store_false",
                           help="Keep newly linked test executables for debugging")
    args = parser.parse_args()
    require(args.jobs > 0, "Jobs must be positive")
    raise SystemExit(0 if run(args.build.resolve(), args.output.resolve(), args.batch_size,
                              args.jobs, args.temporary_binaries, args.routine) else 1)
