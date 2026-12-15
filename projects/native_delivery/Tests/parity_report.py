"""Compare exported JudasJS players and inventory the dispatches actually observed.

Only successful, paired launcher proofs contribute evidence. A matching result
category says nothing about the exact value unless the underlying proof checks it.
Run serially under tools/workspace_storage.py from a matching desktop build.
"""
import argparse
import hashlib
from collections import defaultdict
from datetime import datetime, timezone
from itertools import zip_longest
import json
import os
from pathlib import Path
import re
import subprocess
import sys

from compiled_matrix import REPO, HERE, digest
from player_trace import require, rows
from prove_services import CASES
from prove_surface import check_names
from language_campaign import language, SUITES


OBSERVATIONS = HERE / "gameplay_observations.json"
INVENTORY = REPO / "docs/judasjs/api-inventory.json"
GAMES = {p.parent.name: p for p in sorted((REPO / "projects").glob("*/*.judasproj"))}
CHECKS = {
    "developer_lab": "Deliberate script fault, isolation, pause, resume, reload and four matching images",
    "balance": "Two-leg balance diagnostics, motor handoff, physical ownership, cancellation and cleanup",
    "loopback": "Client join, interest, input, rejected writes and replicated acknowledgement from a same-player local host",
    "renderer_v2_lab": "Split-screen player maps, pointer capture and rollback, viewport projection and materials",
    "components": "Sheet picking, loads, attachment release, powertrain enable and revision-checked part removal",
    "hair_fur_lab": "Weather profile validation, crosswind, quality, transition, strike and recovery",
    "pool": "Basic Water property validation, flow, detached reads and reset",
    "basin": "Suspend and resume Grid Water at simulation boundaries during movement",
    "payloads": "Signal descriptor validation, limits, isolation, deferred delivery and post-error recovery",
    "connected_workshop": "Loopback host, registration, replicated state, ownership, stale handles and shutdown",
    "streaming": "Region activation, transfer, pinning, unload and restored crate registration",
    "rig": "Joint poses, sockets, layers, limbs and multi-target IK on the studio performer",
    "ragdoll": "Published ragdoll example, impulse, body lifetime, physical modes and unavailable balance",
    "motion": "Character motion, duplicate IDs, detachment, pose ordering, synthetic multi-touch, tilt and haptics",
    "preferences": "Settings write, reload, reset, preview and rollback via launcher, live backend switch via unpinned binary",
    "physics_stress_lab": "Body queries, gravity, impulses, kinematic target, joints and sleeping body wake",
    "menu_workshop": "Preview camera, exposure, input, localization, profile scopes and inventory",
    "tilemap_workshop": "Queued save cancellation, busy rejection, successful save, collection and two scene switches",
    "vehicle_v2_workshop": "Wheel configuration, driving, braking, steering and vehicle selection",
    "particle_v2_lab": "Particle commands, impact deposition and contact material changes",
    "materials": "Panel connection failure, transmission disconnection, explicit fracture and disk restore",
    "ai_workshop": "Reservations, sensing, agent decisions and movement under changing needs",
    "surface": "Input edges, lookup, conversion and exception handling, velocity, UI, query misses, slot rejection, reload",
    "chain": "Rebound, signal, spawn, destruction, state restore and two-way save exchange",
    "browser_player_lab": "Movement, camera, jump, input, screenshots, two-way save exchange and scene reset",
    "basic_water_lab": "Swimming and slot restore",
    "water_v2_workshop": "Grid water, swimming and slot restore",
    "audio_lab": "Emitter and group state, playback commands, invalid settings and recovery",
    "animation_studio": "Playback, root motion, authored markers and interactions",
    "terrain_v2_workshop": "Terrain edits, navigation queries, invalid filters and crossing between disconnected surfaces",
    "native_delivery": "Contact and sensor phases, targeted signals, batched queries, menu and retry",
    "terrain_v2_planet_workshop": "World origin change, local and absolute points, planet sampling and collision readiness",
}
KINDS = {"operation": "nativeOperations", "callback": "callbacks"}
OUTCOMES = {"throw", "undefined", "null", "true", "false", "number", "string", "object", "other"}
ROUTES = {
    "developer_lab": {"fault"},
    "preferences": {"write", "read", "reset", "unlocked"},
    "surface": {"api"},
    "chain": {"save", "load", "exchange/load"},
    "browser_player_lab": {"start", "load", "exchange/load"},
    "basic_water_lab": {"swim", "reload"},
    "water_v2_workshop": {"swim", "reload"},
    "native_delivery": {"service", "menu"},
    "ai_workshop": {"service", "restore"},
    "materials": {"service", "restore"},
}


def read_trace(path, inventory):
    mode = None
    events, waits = [], []
    waiting = False
    frames = 0
    with path.open() as lines:
        for line in lines:
            if line.startswith("JudasJSWait "):
                marker = line.strip()
                require(marker == ("JudasJSWait end" if waiting else "JudasJSWait begin"),
                        f"unbalanced wait markers in {path}")
                waiting = not waiting
                frames += int(waiting)
                continue
            if not line.startswith("JudasJSParity "):
                continue
            _, runtime, kind, name, outcome = line.split()
            require(runtime in ("native", "source") and mode in (None, runtime), f"invalid or inconsistent runtime in {path}")
            mode = runtime
            require(kind in KINDS and name in inventory[KINDS[kind]], f"unknown {kind} {name}")
            require(outcome in OUTCOMES, f"unknown return category {outcome}")
            if waiting and kind == "callback":
                require(name in ("update", "uiUpdate", "presentationUpdate"),
                        f"unexpected {name} callback during a zero-clock wait in {path}")
            (waits if waiting else events).append((kind, name, outcome))
    require(not waiting, f"unterminated service wait in {path}")
    require(mode and events, f"missing gameplay binding trace in {path}")
    return mode, events, waits, frames


def signature(values):
    data = json.dumps(values, ensure_ascii=False, separators=(",", ":")).encode()
    return hashlib.sha256(data).hexdigest()


def observation(case, path, events):
    log = path.with_suffix(".log")
    if case == "developer_lab":
        log = path.parent / "out"
    frames = rows(log)
    messages = [line.strip() for line in log.read_text().splitlines() if line.startswith("JS: ")]
    if case == "browser_player_lab":
        # Validate every asynchronous wait callback, then compare the exact
        # simulated frames. The number of zero-clock callbacks depends on I/O.
        from prove_browser import probes
        messages = [m for m in messages if not m.startswith("JS: PLAYER_PROBE ")] + probes(log)
    return dict(ordered=len(events), events=signature(events), frames=len(frames),
                trajectory=signature(frames), messages=len(messages), gameplay=signature(messages))


def observe(folder, inventory, case, recordings=None):
    pairs = defaultdict(dict)
    players = {}
    for path in sorted(folder.rglob("*.trace")):
        # Exchange launches use the same route name in a separate user directory.
        exchange = path.parent.name == "exchange" or path.parent.name.startswith("cross-")
        route = ("exchange/" if exchange else "") + path.stem
        mode, events, waits, frames = read_trace(path, inventory)
        if recordings is not None:
            expected = recordings[case][route]
            actual = observation(case, path, events)
            changed = [field for field in actual if actual[field] != expected[field]]
            require(not changed, f"{case}/{route} {mode} changed recorded {', '.join(changed)}")
        player = path.with_suffix(".sha256").read_text().strip()
        require(re.fullmatch("[a-f0-9]{64}", player) and players.setdefault(mode, player) == player,
                f"{mode} player identity changed during {case}")
        require(mode not in pairs[route], f"duplicate {mode} route {route}")
        pairs[route][mode] = events, waits, frames, digest(path)
    expected = {"run"} if case.startswith("matrix:") else ROUTES.get(case, {"service"})
    require(set(pairs) == expected, f"{case} expected routes {sorted(expected)}, saw {sorted(pairs)}")
    if recordings is not None:
        require(set(pairs) == set(recordings[case]), f"{case} missing or stale route recordings")
    observed, routes = defaultdict(set), {}
    for route, sides in sorted(pairs.items()):
        require(set(sides) == {"native", "source"}, f"incomplete pair for {route}")
        native, waits, frames, trace = sides["native"]
        reference, other_waits, other_frames, other_trace = sides["source"]
        if native != reference:
            i = next(i for i, (a, b) in enumerate(zip_longest(native, reference)) if a != b)
            raise RuntimeError(f"{route} gameplay call {i+1} native {native[i:i+3]} source host {reference[i:i+3]}")
        for kind, name, outcome in native:
            observed[kind, name].add(outcome)
        # Service waits can perform different numbers of zero-clock UI updates.
        # Report them separately. They do not count toward gameplay coverage.
        routes[route] = dict(orderedCalls=len(native), traces=dict(native=trace, source=other_trace),
                             nativeWaitFrames=frames, sourceWaitFrames=other_frames,
                             nativeWaitCalls=len(waits), sourceWaitCalls=len(other_waits),
                             sameWaitSequence=waits == other_waits)
    require(players["native"] != players["source"], "same player used in both modes")
    return observed, routes, players


def coverage(inventory, successes):
    result = {}
    for kind, field in KINDS.items():
        sampled, rejected, missing = {}, {}, []
        for name in sorted(inventory[field]):
            hits = {case: sorted(rows[kind, name]) for case, rows in successes.items() if (kind, name) in rows}
            if not hits:
                missing.append(name)
            elif all(outcomes == ["throw"] for outcomes in hits.values()):
                rejected[name] = hits
            else:
                sampled[name] = hits
        results = {name:{v for outcomes in hits.values() for v in outcomes} for name,hits in sampled.items()}
        result[field] = dict(total=len(inventory[field]), returned=len(sampled), rejectedOnly=len(rejected),
                             unobserved=len(missing), paired=sampled, exceptionsOnly=rejected, open=missing,
                             alsoThrew=sorted(k for k,v in results.items() if "throw" in v),
                             trueOnly=sorted(k for k,v in results.items() if v-{"throw"} == {"true"}),
                             nullOnly=sorted(k for k,v in results.items() if v-{"throw"} == {"null"}),
                             falseOnly=sorted(k for k,v in results.items() if v-{"throw"} == {"false"}))
    return result


def source():
    def git(*args):
        return subprocess.check_output(["git", *args], cwd=REPO, text=True).strip()
    return dict(commit=git("rev-parse", "HEAD"), dirty=bool(git("status", "--porcelain")))


def write_report(folder, report):
    target = folder / "coverage.json"
    target.with_suffix(".tmp").write_text(json.dumps(report, indent=2, sort_keys=True)+"\n")
    target.with_suffix(".tmp").replace(target)


def run_language(args, report):
    result = report["language"]
    if args.language:
        result.update(language(args.language))
        if args.checker:
            checker = digest(args.checker)
            require(all(s["check"] == checker for s in result["suites"].values()),
                    "generated suites used a different checker")
    if args.checker:
        library = args.evidence / "library.json"
        with (args.evidence / "library.log").open("w") as log:
            subprocess.run([sys.executable, "-B", REPO / "scripts/compiled_standard_library.py",
                            args.checker, "--require-synchronous", "--report", library],
                           check=True, cwd=REPO, stdout=log, stderr=subprocess.STDOUT, timeout=120)
        result["library"] = json.loads(library.read_text())
        result["checker"] = digest(args.checker)
    if args.examples:
        print("CHECK exported language examples", flush=True)
        folder = args.evidence / "examples"
        with (args.evidence / "examples.log").open("w") as log:
            subprocess.run([sys.executable, "-B", HERE / "prove_language.py",
                            args.build, args.launcher, args.scratch, folder],
                           check=True, cwd=REPO, stdout=log, stderr=subprocess.STDOUT, timeout=2400)
        result["examples"] = json.loads((folder / "summary.json").read_text())


def generated_ok(result):
    return not any(result[key] for key in ("mismatches", "missingSuites", "missingControls", "smallerSuites"))


def execute(args, case, folder):
    common = [args.build, args.launcher, args.scratch, folder]
    if case.startswith("matrix:"):
        cmd = [HERE / "compiled_matrix.py", *common, case.split(":")[1]]
    elif case in ("chain", "surface"):
        folder.mkdir()
        cmd = [HERE / f"prove_{case}.py", *common]
    elif case in CASES:
        cmd = [HERE / "prove_services.py", *common, case]
    else:
        cmd = [HERE / "prove_compiled_projects.py", *common, case]
    with folder.with_suffix(".log").open("w") as out:
        subprocess.run([sys.executable, "-B", *cmd], check=True, cwd=REPO, stdout=out,
                       stderr=subprocess.STDOUT, env=dict(os.environ, JUDAS_TRACE_BINDINGS="1",
                                                         SDL_AUDIODRIVER="dummy"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("build", "launcher", "scratch", "evidence"):
        parser.add_argument(key, type=lambda s: Path(s).resolve())
    parser.add_argument("--cases", nargs="+", choices=[*CHECKS, *("matrix:"+n for n in GAMES)])
    parser.add_argument("--matrix", action="store_true", help="Also run the short replay of every bundled game")
    parser.add_argument("--language", type=Path, help="Directory of generated differential suite JSON reports")
    parser.add_argument("--checker", type=lambda p: Path(p).resolve(),
                        help="Audit standard-library descriptors and check the campaign binary identity")
    parser.add_argument("--examples", action="store_true", help="Also export and run the independent language examples")
    args = parser.parse_args()
    cases = list(args.cases or CHECKS)
    if args.matrix:
        cases.extend("matrix:"+n for n in GAMES)
    args.evidence.mkdir(parents=True, exist_ok=False)
    inventory = json.loads(INVENTORY.read_text())
    baseline = json.loads(OBSERVATIONS.read_text())
    require(baseline["inventory"] == digest(INVENTORY), "API inventory needs reviewed observations")
    report = dict(schema=2, recordings=dict(commit=baseline["source"], sha256=digest(OBSERVATIONS)), inventory=digest(INVENTORY), exporter=digest(args.build / "judas_export"),
                  started=datetime.now(timezone.utc).isoformat(timespec="seconds"), source=source(),
                  launcher=digest(args.launcher), cases={}, failures={},
                  scope="Linux standalone and source players against recorded dispatches, frames and messages. Other values need explicit assertions.")
    report["language"] = dict(suites={}, missingSuites=sorted(SUITES), smallerSuites=[], missingControls=[],
                              compared=0, matched=0, mismatches=0, separateContracts=0, library=None, examples=None)
    report["pending"] = list(dict.fromkeys(cases))
    report["publicSurface"] = dict(documented=len(inventory["symbols"]), reflected=None,
                                   scope="Name agreement with the inventory. Dispatch coverage is separate.")
    report["unrun"] = sorted(set([*CHECKS, *("matrix:"+n for n in GAMES)]) - set(cases))
    successes = {}
    report.update(coverage(inventory, successes))
    write_report(args.evidence, report)
    try:
        run_language(args, report)
        if args.language and not generated_ok(report["language"]):
            raise RuntimeError("generated comparisons incomplete or mismatched")
    except Exception as error:
        report["failures"]["language"] = str(error)
        print("FAIL language", str(error)[:500], flush=True)
    write_report(args.evidence, report)
    for case in dict.fromkeys(cases):
        folder = args.evidence / case.replace(":", "-")
        print("CHECK", case, flush=True)
        try:
            execute(args, case, folder)
            observed, routes, players = observe(folder, inventory, case, baseline["cases"])
            checks = CHECKS.get(case, "48 entity samples including scene reload")
            record = dict(checks=checks, routes=routes, players=players)
            if case == "surface":
                names = json.loads((folder / "reflected.json").read_text())
                check_names(names, inventory)
                report["publicSurface"]["reflected"] = len(names)
            if case.startswith("matrix:"):
                item, = json.loads((folder / "summary.json").read_text())
                require(item["matched"] and item["frames"] == 48 and players ==
                        dict(native=item["player"], source=item["source"]), "incorrect matrix result or binary")
                record["imageMatch"] = item["imageMatch"]
                record["screenshots"] = item["screenshots"]
            report["cases"][case] = record
            successes[case] = observed
        except Exception as error:
            report["failures"][case] = str(error)
            print("FAIL", case, str(error)[:500], flush=True)
        report.update(coverage(inventory, successes))
        report["pending"] = [c for c in dict.fromkeys(cases) if c not in successes and c not in report["failures"]]
        write_report(args.evidence, report)
        print("Returned", report["nativeOperations"]["returned"], "operations and",
              report["callbacks"]["returned"], "callbacks", flush=True)
    if report["recordings"]["sha256"] != digest(OBSERVATIONS) or report["source"] != source() or report["exporter"] != digest(args.build / "judas_export") or \
            report["inventory"] != digest(INVENTORY) or report["launcher"] != digest(args.launcher):
        report["failures"]["identity"] = "source, inventory, exporter or launcher changed during the run"
    report["completed"] = datetime.now(timezone.utc).isoformat(timespec="seconds")
    write_report(args.evidence, report)
    return bool(report["failures"])


if __name__ == "__main__":
    sys.exit(main())
