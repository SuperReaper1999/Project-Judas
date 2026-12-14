"""Exercise Delivery's real rebound callback through a fresh-process save restore."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory, mkdtemp

from compiled_matrix import HERE, REPO
from player_trace import require, run_trace


# Instrument only the disposable subscriber. Leave both collision scripts intact.
SIGNAL = """
        const spawn = x => world.spawnPrefab('248ca2c01ae1684d44885237c41f24d2',
            {position:{x,y:50,z:50}});
        const first = spawn(50), second = spawn(55);
        this.state.chain = {removed:first.id, kept:second.id};
        console.log('CHAIN '+JSON.stringify(['signal',this.state.ticks,senderId,
            payload.closing,payload.normalImpulse,first.id,second.id]));
        first.destroy();
"""

TICK = """
        const chain = this.state.chain;
        if (chain && !this.checked) {
            this.checked = true;
            const kept = world.entity(chain.kept);
            console.log('CHAIN '+JSON.stringify([this.loaded ? 'restore' : 'commit',
                this.state.ticks, this.state.sender, this.state.impact,
                world.entity(chain.removed).valid, kept.valid, kept.transform.position.x]));
            if (this.loaded) kept.destroy();
        } else if (chain && this.loaded && !this.finished) {
            this.finished = true;
            console.log('CHAIN '+JSON.stringify(['cleanup',world.entity(chain.kept).valid]));
        }
"""


def stage(work):
    project = work / "game"
    shutil.copytree(HERE.parent, project, ignore=shutil.ignore_patterns("Tests", "Saves", ".cache"))
    assets = project / "Assets"
    for suffix in ("", ".judasmeta"):
        source = REPO / "projects/physics_stress_lab/Assets/prefabs" / ("box.judasprefab" + suffix)
        shutil.copy2(source, assets / source.name)
    guide = assets / "guide.js"
    text = "import {console} from 'judas';\n" + guide.read_text()
    for marker, code in (("onSignal({senderId, payload}) {", SIGNAL),
                         ("restore() {", "this.loaded = true;"), ("fixedUpdate(dt) {", TICK)):
        require(text.count(marker) == 1, f"unexpected Delivery subscriber: {marker}")
        text = text.replace(marker, marker + code)
    guide.write_text(text)
    # Preserve the prefab's two tags and their original numeric IDs.
    manifest = project / "Delivery.judasproj"
    tags = 'JudasClassification 1 4 4 0 "stress_dynamic" 1 "arcade_drive" 2 "arcade_chassis" 3 "loose_piece" 1 1 0 "Default" 1 1 0 "Default" '
    with manifest.open("a") as stream:
        print("classification", json.dumps(tags), file=stream)
    return manifest


def events(root, name):
    return [json.loads(line.split("CHAIN ", 1)[1]) for line in (root / (name + ".log")).read_text().splitlines()
            if line.startswith("JS: CHAIN ")]


def verify(root):
    saved, loaded = events(root, "save"), events(root, "load")
    require(len(saved) == 2 and len(loaded) == 2, f"unexpected events {saved} {loaded}")
    signal, commit = saved
    require(signal[:3] == ["signal", 156, "4005"], f"unexpected rebound {signal}")
    speed, impulse, removed, kept = signal[3:]
    require(abs(speed - 9.6) < 1e-5 and impulse == 2160, "wrong contact payload")
    require(removed != kept and all(isinstance(i, str) and int(i) > 0 for i in (removed, kept)),
            "spawned handles must be distinct string IDs")
    state = [4005, speed, False, True, 55]
    require(commit == ["commit", 156, *state], f"spawn/destruction failed {commit}")
    require(loaded == [["restore", 186, *state], ["cleanup", False]], f"restore failed {loaded}")
    return saved + loaded


def run(build, launcher, scratch, evidence):
    with TemporaryDirectory(dir=scratch) as tmp:
        work = Path(tmp)
        project = stage(work)
        previous = None
        runs = []
        trajectories = {}
        load = "LOAD_SLOT test-chain 0\nWAIT_SERVICES save 30000 0\n"
        for mode in ("native", "mixed"):
            root = Path(mkdtemp(prefix="chain-"+mode+"-", dir=evidence))
            print(root, flush=True)
            package = work / mode
            package.mkdir()
            entry = package / "PlayVulkan.sh"
            shutil.copy2(launcher, entry)
            with (root / "build.log").open("w") as out:
                subprocess.run([build / "judas_export", "--"+mode, project, package / "Impact"],
                               check=True, timeout=1200, stdout=out, stderr=subprocess.STDOUT)
                if mode == "native":
                    subprocess.run([sys.executable, HERE / "audit_link.py", "--desktop", build,
                                    package / "Impact/judas"], check=True, stdout=out, stderr=subprocess.STDOUT)
            run_trace(entry, root, previous, "save", 4003, 186,
                      "SAVE_SLOT test-chain 185\nWAIT_SERVICES save 30000 185\n")
            require(len(list((root / "user").rglob("test-chain.save"))) == 1, "missing chain save")
            trajectories[root] = run_trace(entry, root, previous, "load", 4003, 20, load)
            rows = verify(root)
            print(rows, flush=True)
            if previous:
                require(rows == events(previous, "save") + events(previous, "load"), "chain changed")
            previous = root
            runs.append((entry, root))

        # Copy only the other player's slot into an otherwise empty user directory.
        previous = None
        for (entry, own), (_, source) in zip(runs, reversed(runs)):
            cross = own / "exchange"
            cross.mkdir()
            slot = next((source / "user").rglob("test-chain.save"))
            target = cross / slot.relative_to(source)
            target.parent.mkdir(parents=True)
            shutil.copy2(slot, target)
            samples = run_trace(entry, cross, previous, "load", 4003, 20, load)
            require(events(cross, "load") == events(own, "load"), "exchanged save changed events")
            require(samples == trajectories[own], "exchanged save changed trajectory")
            previous = cross
        print("PASS rebound, signal, two spawns, destruction, fresh restore and two-way slot exchange")

if __name__ == "__main__":
    run(*(Path(p).resolve() for p in sys.argv[1:]))
