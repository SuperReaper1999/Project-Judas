"""Stage two identical scripted IK actors and exercise their native Play Inspector."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil

from prove_editor_play import REPO, require, toolbar


def stage(root):
    fixture = REPO / "tests/fixtures/ik"
    assets = root / "Assets"
    assets.mkdir(parents=True)
    (root / "Scenes").mkdir()
    project = root / "Live Inspector.judasproj"
    project.write_text('JudasProject 1\nname "Live Inspector"\nstartup-scene "Scenes/Lab.judas"\n'
                       'assets-dir "Assets"\nscenes-dir "Scenes"\nsaves-dir "Saves"\n'
                       'save-identity "' + hashlib.sha256(b'judas-live-fields-lab').hexdigest() + '"\n')
    for name in ("figure.judasmodel", "figure.judasmodel.judasmeta", "LICENSE.txt"):
        shutil.copyfile(fixture / name, assets / name)
    shutil.copyfile(Path(__file__).with_name("live_fields.js"), assets / "Carrier.js")
    hud = (REPO / "projects/browser_player_lab/Assets/hud.judasui").read_text().splitlines()
    panels = [f'"{name}" "canvas" 1 0 1 1 0 0 1 0 0 0 0 12 596 {width} 114 0 0 0 0 0 0 0 0 0 0 0 0 0 0 '
              f'{color} 1 1 1 1 8 18 0 0 1 "" "" ""'
              for name, width, color in (("footer", 1256, ".018 .042 .073 .94"), ("accent", 7, ".08 .86 .76 1"))]
    rows = [("A", 200, 26, 340, 32, ".33 1 .89 1"), ("B", 760, 26, 340, 32, "1 .73 .4 1"),
            ("score", 40, 600, 1200, 30, "1 1 1 1"), ("controls", 40, 648, 1200, 26, ".70 .83 .97 1")]
    labels = [f'"{name}" "canvas" 2 0 1 1 0 1 1 0 0 0 0 {x} {y} {width} 58 0 0 0 0 0 0 0 0 0 0 0 0 '
              f'0 0 0 0 0 0 {color} 8 {size} 0 0 1 "" "" ""' for name, x, y, width, size, color in rows]
    elements = [hud[2], *panels, *labels]
    (assets / "Counters.judasui").write_text("\n".join([hud[0], f"1280 720 1 1 0 {len(elements)}", *elements, ""]))

    def meta(name, kind):
        identity = hashlib.sha256(name.encode()).hexdigest()[:32]
        (assets / (name + ".judasmeta")).write_text(
            f'JudasAssetMeta 1\nid "{identity}"\ntype {kind}\nsource "{name}"\n')
        return identity

    script = meta("Carrier.js", "script")
    ui = meta("Counters.judasui", "ui")
    scene = json.loads((fixture / "configuration.judas").read_text())
    scene["data"]["settings"].update({"name": "Live Inspector", "ambient": [.32, .37, .45],
                                      "sun-direction": [-.4, .7, -.35],
                                      "sun-color": [1.1, 1.05, 1], "background-color": [.04, .068, .11]})
    fields = scene["data"]["objects"][0]["fields"]
    actor = {k: v for k, v in fields.items() if not k.startswith(("motor.", "ragdoll."))}
    actor.update({"render.color": [.54, .65, .78], "scripts": 1, "script.0.id": 1,
                  "script.0.asset": script, "script.0.enabled": True,
                  "script.0.properties": '{"label":"AMMO","internal":19}', "animation.clip": "Carry"})
    objects = scene["data"]["objects"] = []

    def add(index, name, position, settings):
        objects.append({"id": index, "name": name, "fields": {"rotation": [1, 0, 0, 0], "scale": [1, 1, 1],
                                                              **settings, "position": position}})

    def box(index, name, position, size, color):
        render = {k: v for k, v in actor.items() if k.startswith("render.")}
        add(index, name, position, {**render, "render": {"symbol": "box"}, "render.mesh-asset": "",
                                    "render.half-extents": size, "render.color": color})

    # Face the editor's opening view as well as the gameplay camera. In
    # particular, never start the user on the back side of the stage wall.
    for i, (name, x, color) in enumerate((("A", .78, [.04, .75, .64]), ("B", -.78, [.96, .42, .07]))):
        add(10+i, "Carrier " + name, [x, 0, 0], {**actor, "rotation": [0, 0, 1, 0]})
        box(20+i, "Grip " + name, [x, 1.05, -.43], [.385, .045, .055], color)
        box(30+i, "Marker " + name, [x, -.024, -.09], [.56, .022, .49], color)
    box(40, "Floor", [0, -.08, 0], [5, .05, 4], [.11, .16, .21])
    box(41, "Backdrop", [0, 1.5, 1.1], [5, 2, .1], [.08, .13, .19])
    add(50, "Game HUD", [0, 0, 0], {"ui.asset": ui, "ui.name": "lab", "ui.enabled": True})
    for index, x in ((60, 1.31), (61, .25)):
        box(index, "Target " + str(index - 59), [x, 1.25, -.43], [.085, .023, .04], [1, .74, .06])
    (root / "Scenes/Lab.judas").write_text(json.dumps(scene, indent=2) + "\n")
    return project


def run(args):
    root = args.evidence.resolve()
    root.mkdir(parents=True, exist_ok=False)
    project = stage(root / "Lab")
    print(project, flush=True)
    if args.stage_only:
        return
    scene = project.parent / "Scenes/Lab.judas"
    script = project.parent / "Assets/Carrier.js"
    before = scene.read_bytes()
    authored = script.read_bytes()
    evidence = root / "play"
    expected = {
        "temporary": ["Scene click selects Carrier A", "empty Scene click", "Play & tune opens Game",
                      "Scene click selects the live Carrier B", "hovering keeps the mouse free",
                      "live field accepts native text",
                      "typed 999 reached script", "lock held through normal caps", "B remains independent", "unlock restored",
                      "solved off hand moved", "boolean, string and entity edits", "temporary edits left no"],
        "copy": ["old Play token rejected", "choosing values alone leaves scene unchanged", "explicit copy is one document transaction",
                 "copy did not restart", "only selected effective values persisted"],
        "replay": ["old Play token rejected", "only selected effective values persisted", "drag control nudged"],
    }
    steps = [(label, lambda index=index: (evidence / f"toolbar.{index}.fields").touch())
             for index, label in enumerate(expected)]
    result = {"editor": str(args.editor.resolve()), "backend": args.backend,
              "editorSha256": hashlib.sha256(args.editor.read_bytes()).hexdigest(),
              "sceneSha256": hashlib.sha256(before).hexdigest(),
              "scriptSha256": hashlib.sha256(authored).hexdigest(), "cycles": {}}
    for label, log, _ in toolbar(args.editor.resolve(), project, evidence, steps, args.backend,
                                 installed=args.installed):
        require("diagnostics=0" in log and "FAIL" not in log, f"{label}: {log}")
        checks = [line for line in log.splitlines() if line.startswith("[editor navigation]") and
                  line.endswith(": PASS")]
        for item in [*expected[label], "Game captured input", "Shift+F1 focuses", "Inspector chooser selects Carrier A",
                     "fresh actors", "Stop released live targets",
                     "Play cycle returned to the unchanged document"]:
            require(any(item in line for line in checks), f"{label}: missing check {item}")
        require(log.count("[native Play]") == 1, f"{label}: expected one build decision on Play")
        for owner in (10, 11):
            require(log.count(f"CompiledScript owner={owner} slot=1 phase=start") == 1,
                    f"{label}: unexpected starts on {owner}")
        require(scene.read_bytes() == before and script.read_bytes() == authored, "Play wrote project files")
        trace = [line for line in log.splitlines() if line.startswith(("[native Play]", "[live Inspector]"))]
        result["cycles"][label] = {"passed": checks, "observations": trace}
        print(f"{label} passed {len(checks)} checks", *trace, sep="\n", flush=True)
    for name in ("scene-edit", "scene-play", "chooser", "before", "capped", "locked", "tuned"):
        require((evidence / f"toolbar.0.{name}.png").stat().st_size > 0, f"missing {name} screenshot")
    (root / "results.json").write_text(json.dumps(result, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--editor", type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    parser.add_argument("--backend", choices=["vulkan", "opengl"], default="vulkan")
    parser.add_argument("--stage-only", action="store_true")
    parser.add_argument("--installed", action="store_true", help="Resolve the editor's SDK without the checkout")
    args = parser.parse_args()
    if not args.stage_only and not args.editor:
        parser.error("--editor is required unless --stage-only is used")
    run(args)
