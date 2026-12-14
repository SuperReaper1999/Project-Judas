"""Serial Linux export and launcher comparison for bundled projects.

Use a guarded build directory, a matching ordinary Release player, a launcher
which starts ./Impact/judas, and disposable working storage. Each pair of
exports is removed when its comparison ends. Keep compact logs and hashes.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from player_trace import run_trace, require

REPO = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent


def digest(file):
    return hashlib.sha256(file.read_bytes()).hexdigest()


def observer(project):
    startup = re.search(r'^startup-scene "([^"]+)"', project.read_text(), re.M)
    path = startup[1] if startup else json.loads(project.read_text())["data"]["startupScene"]
    scene = (project.parent / path).read_text()
    if scene.lstrip().startswith("{"):
        for obj in json.loads(scene)["data"]["objects"]:
            if obj.get("fields", {}).get("script.0.asset"):
                return int(obj["id"])
    attached = re.findall(r'^object (\d+) [^\n]+((?:(?!^object ).)*)', scene, re.S | re.M)
    for key, content in attached:
        if "script.0.asset " in content:
            return int(key)
    raise RuntimeError("no scripted object in startup scene")


def compare(project, args):
    name = project.parent.name
    work = args.evidence / name
    work.mkdir()
    log = work / "build.log"

    def invoke(*command, timeout=300):
        with log.open("a") as out:
            subprocess.run(command, cwd=REPO, stdout=out, stderr=subprocess.STDOUT, check=True, timeout=timeout)

    entity = observer(project)
    with tempfile.TemporaryDirectory(prefix="compiled-", dir=args.scratch) as temp:
        # Export may refresh imported asset metadata. Both players should see
        # one disposable copy, even when the original project is writable.
        game = Path(temp) / "game"
        shutil.copytree(project.parent, game, ignore=shutil.ignore_patterns("Saves", ".cache", "Tests"))
        project = game / project.name
        native, mixed = [Path(temp) / n for n in ("native", "mixed")]
        for player in (native, mixed):
            player.mkdir()
            shutil.copy2(args.launcher, player / "PlayVulkan.sh")
            (work / player.name).mkdir()
        invoke(args.build / "judas_export", "--native", project, native / "Impact", timeout=1200)
        invoke(args.build / "judas_export", "--mixed", project, mixed / "Impact")
        invoke(sys.executable, HERE / "audit_link.py", "--desktop", args.build, native / "Impact/judas")
        routes = []
        for player in (native, mixed):
            root = work / player.name
            route = f"SCREENSHOT 15 {root}/scene.png\nRELOAD_SCENE 24\nWAIT_SERVICES scene 30000 24\n"
            rows = run_trace(player / "PlayVulkan.sh", root, work / "native" if player == mixed else None,
                             "run", entity, 48, route)
            require("script asset=" not in (root / "run.trace").read_text(), f"{player.name} script fault")
            routes.append((root, rows))
        frames_match = routes[0][1] == routes[1][1]
        images = [digest(path / "scene.png") for path, _ in routes]
        return dict(project=name, entity=entity, player=digest(native / "Impact/judas"),
                    mixed=digest(mixed / "Impact/judas"),
                    frames=len(routes[0][1]), matched=frames_match, screenshots=images,
                    imageMatch=images[0] == images[1])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("build", "launcher", "scratch", "evidence"):
        parser.add_argument(name, type=lambda s: Path(s).resolve())
    parser.add_argument("names", nargs="*")
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=False)
    results = []
    projects = {p.parent.name: p for p in sorted((REPO / "projects").glob("*/*.judasproj"))}
    for name in args.names or projects:
        print("CHECK", name, flush=True)
        try:
            report = compare(projects[name], args)
            print("PASS", name, "48 logged frames, image match", report["imageMatch"], flush=True)
        except Exception as e:
            report = dict(project=name, error=str(e))
            print("FAIL", name, str(e)[:300], flush=True)
        results.append(report)
        (args.evidence/"summary.json").write_text(json.dumps(results, indent=2)+"\n")
    failed = [r["project"] for r in results if "error" in r]
    print(f"{len(results)-len(failed)}/{len(results)} matching launcher traces, failures {failed}")
    sys.exit(bool(failed))
