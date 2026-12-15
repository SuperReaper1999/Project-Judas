"""Produce a compact, dated index from a complete clean exported-player run.

Keep process logs, hashes of individual traces, save slots and screenshots in
local evidence. This index names one reproducible witness for each observed
outcome. The run's coverage.json keeps every case in which it was observed.
"""
import argparse
import json
from pathlib import Path

from compiled_matrix import REPO, digest
from language_campaign import SUITES, emitter_hash
from parity_report import CHECKS, GAMES, INVENTORY, KINDS, OBSERVATIONS, coverage, generated_ok, observe, source
from player_trace import require
from prove_surface import check_names


def witnesses(section):
    outcome_cases = {}
    for name, rows in {**section["paired"], **section["exceptionsOnly"]}.items():
        cases = {}
        for case in sorted(rows, key=lambda k: (k.startswith("matrix:"), k)):
            for result in rows[case]:
                cases.setdefault(result, case)
        outcome_cases[name] = cases
    return dict(total=section["total"], returned=section["returned"],
                exceptionsOnly=sorted(section["exceptionsOnly"]), unobserved=section["open"],
                alsoThrew=section["alsoThrew"], nullOnly=section["nullOnly"],
                trueOnly=section["trueOnly"], falseOnly=section["falseOnly"],
                witnesses=outcome_cases)


def check_complete(report, inventory):
    require(report["schema"] == 2 and report.get("completed") and not report["source"]["dirty"],
            "snapshot requires a completed run on a clean checkout")
    require(not (report["pending"] or report["failures"] or report["unrun"]) and
            set(report["cases"]) == set(CHECKS) | {"matrix:"+k for k in GAMES},
            "missing or failed gameplay comparisons")
    lang = report["language"]
    require(generated_ok(lang) and set(lang["suites"]) == set(SUITES) and lang["library"] and lang["examples"],
            "missing language comparisons, controls, examples or library inventory")
    require(lang["compared"] == sum(s["count"] for s in lang["suites"].values()) ==
            lang["matched"]+lang["separateContracts"] and
            lang["separateContracts"] == sum(len(s["separateContracts"]) for s in lang["suites"].values()) > 0,
            "inconsistent paired language counts")
    require(lang["generator"] == digest(REPO / "tests/GeneratedPrograms.mjs") and
            lang["emitter"] == emitter_hash() and
            all(r["check"] == lang["checker"] and r["unique"] >= SUITES[key] and not r["mismatches"]
                for key,r in lang["suites"].items()), "stale checker, emitter or generator")
    exported = lang["examples"]
    require(not exported["selectedModules"] and exported["sceneLoads"] == 2 and
            exported["examples"] == exported["matched"]+len(exported["separateContracts"]) ==
            sum(exported["modules"].values()), "incomplete language examples")
    for field in KINDS.values():
        section = report[field]
        seen = [*section["paired"], *section["exceptionsOnly"], *section["open"]]
        require(len(seen) == len(set(seen)) and sorted(seen) == sorted(inventory[field]),
                f"missing or duplicate {field}")


def verify_images(root, item):
    images = [digest(root / mode / "scene.png") for mode in ("native", "source")]
    require(images == item["screenshots"] and item["imageMatch"] is (images[0] == images[1]),
            f"changed image comparison for {root.name}")


def pixel_difference(root):
    # Keep the original byte mismatch even when only the PNG encoding varies.
    from PIL import Image, ImageChops
    with Image.open(root / "native/scene.png") as a, Image.open(root / "source/scene.png") as b:
        if a.size != b.size:
            return dict(nativeSize=a.size, sourceSize=b.size)
        bands = ImageChops.difference(a.convert("RGBA"), b.convert("RGBA")).split()
        changed = bands[0]
        for band in bands[1:]:
            changed = ImageChops.lighter(changed, band)
        return dict(size=a.size, bounds=changed.getbbox(), pixels=a.width*a.height-changed.histogram()[0])


def snapshot(folder):
    report = json.loads((folder / "coverage.json").read_text())
    inventory = json.loads(INVENTORY.read_text())
    require(report["inventory"] == digest(INVENTORY) and report["source"] == source(),
            "run and checkout disagree")
    check_complete(report, inventory)
    baseline = json.loads(OBSERVATIONS.read_text())
    require(report["recordings"] == dict(commit=baseline["source"], sha256=digest(OBSERVATIONS)),
            "recordings changed after capture")
    names = json.loads((folder / "surface/reflected.json").read_text())
    check_names(names, inventory)
    require(report["publicSurface"]["reflected"] == report["publicSurface"]["documented"] == len(names),
            "public surface count changed")
    # Read the original evidence again before copying any totals. A partial
    # or edited summary cannot silently replace failed route comparisons.
    observations, cases, matrix = {}, {}, {}
    for case, item in report["cases"].items():
        case_dir = folder / case.replace(":", "-")
        rows, routes, players = observe(case_dir, inventory, case, baseline["cases"])
        require(item["players"] == players and item["routes"] == routes, f"changed evidence for {case}")
        observations[case] = rows
        count = sum(r["orderedCalls"] for r in routes.values())
        if case.startswith("matrix:"):
            root = case_dir / case.split(":")[1]
            verify_images(root, item)
            matrix[case] = dict(orderedCalls=count, imageMatch=item["imageMatch"])
            if not item["imageMatch"]:
                matrix[case]["difference"] = pixel_difference(root)
        else:
            cases[case] = dict(orderedCalls=count, routes=sorted(routes), checks=item["checks"])
    observed = coverage(inventory, observations)
    require(all(report[k] == observed[k] for k in KINDS.values()), "trace inventory changed")
    lang = report["language"]
    for key,path in (("library","library.json"),("examples","examples/summary.json")):
        require(lang[key] == json.loads((folder / path).read_text()), f"changed {key} summary")
    return dict(schema=2, recordings=report["recordings"], commit=report["source"]["commit"], completed=report["completed"],
                inventory=report["inventory"], exporter=report["exporter"], launcher=report["launcher"],
                scope=report["scope"], cases=cases, bundled48FramesAndReload=matrix,
                publicSurface=report["publicSurface"],
                callbacks=witnesses(observed["callbacks"]), nativeOperations=witnesses(observed["nativeOperations"]),
                language=lang, remaining=[
                    "Operation witnesses describe specific calls. Overloads, argument combinations, sequences and all error branches remain open.",
                    "Wait-frame activity is recorded separately. Wall-clock timing, latency and performance are unqualified.",
                    "Screenshots sample a single frame in the short replay. Audio uses a dummy output, networking uses loopback.",
                    "The generated language campaign is finite. Proxy forwarding and async cleanup have separately checked outcomes.",
                    "Dynamic code evaluation, top-level await and saving suspended activations remain unsupported.",
                    "Editor Play, Web, Android, other games, physical devices and human acceptance require separate checks.",
                ])


def encode(value, level=0):
    """One diffable line per small record, including operation witnesses."""
    compact = json.dumps(value, sort_keys=True, ensure_ascii=False)
    if not isinstance(value, dict) or len(compact) < 220:
        return compact
    indent = "  "*level
    rows = [indent+"  "+json.dumps(k)+": "+encode(v,level+1) for k,v in sorted(value.items())]
    return "{\n"+",\n".join(rows)+"\n"+indent+"}"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("evidence", type=Path)
    args = parser.parse_args()
    result = snapshot(args.evidence)
    (args.evidence / "parity-coverage.json").write_text(encode(result)+"\n")
    print("Indexed", len(result["cases"]), "gameplay checks and", len(result["bundled48FramesAndReload"]), "replays")
