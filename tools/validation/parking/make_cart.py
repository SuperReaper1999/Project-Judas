"""Build one editable parking fixture from the public Parcel Tug assets."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
TUG = HERE.parents[2] / "projects/parcel_tug"


def partition():
    # Two front zones first, unchanged rear reference last. Matching faces
    # use separate node IDs, as required by the rigid partition importer.
    rows = ["JudasFractureSource 1", "settings 1 50000 50000 0 1e-8 4", "neighbour-filter 1"]
    for i, key in enumerate(("left", "right", "aft-left", "aft-right")):
        x = .3 if i % 2 else -.3
        z, depth = (-.8, .4) if i < 2 else (.4, .8)
        for j in range(8):
            rows.append(f"node {x+(.3 if j&1 else -.3):g} {.22 if j&2 else -.22:g} "
                        f"{z+(depth if j&4 else -depth):g}")
        for a, b in ((1,3),(3,2),(2,6),(6,4),(4,5),(5,1)):
            rows.append(f"tet {8*i} {8*i+a} {8*i+b} {8*i+7}")
        nodes = " ".join(str(8*i+j) for j in range(8))
        cells = " ".join(str(6*i+j) for j in range(6))
        rows.append(f'part "{key}" {x} 0 {z} .3 .22 {depth} 8 {nodes} 6 {cells}')
    for key, a, b, bit, face in (
            ("front", 0, 1, 1, "1 0 0 0 0 -.8 .352"),
            ("back", 2, 3, 1, "1 0 0 0 0 .4 .704"),
            ("left-web", 0, 2, 4, "0 0 1 -.3 0 -.4 .264"),
            ("right-web", 1, 3, 4, "0 0 1 .3 0 -.4 .264")):
        pairs = " ".join(f"{8*a+j+bit} {8*b+j}" for j in range(8) if not j & bit)
        rows.append(f'bond "{key}" {a} {b} {face} 4 {pairs}')
        rows.append(f'material "{key}" 145000 32000 1400 230 2500 1000 8000 1800 .16 .23')
    return "\n".join(rows + ["end", ""])


def scene():
    text = (TUG / "Scenes/bay.judas").read_text()
    text = text.replace("next-id 60", "next-id 10101").replace("Parcel Tug Bay", "Parcel Cart Parking")
    text = text.replace('object 3 "Parcel tug"', 'object 3 "Deforming vehicle"')
    text = text.replace('object 4 "Independent', 'object 9 "Independent')
    # The existing experimental adapter uses owner 3, panel 9 and stop 10100.
    shafts = [dict(name=f"hub{i}", kind="wheel", inertia=1, initialAngularVelocity=0,
                   viscousDrag=0, target=str(i), bearing="0", axis=[1,0,0]) for i in range(10,14)]
    graph = dict(version=1, enabled=True, shafts=shafts, sources=[], links=[], brakes=[])
    text = text.replace('  deformable.asset', '  powertrain.graph ' +
                        json.dumps(json.dumps(graph, separators=(',', ':'))) + '\n  deformable.asset', 1)
    # Panel nodes are authored in cart space. Undo each front part's
    # centre offset before binding the two edge groups to that part.
    for side, sign, offset in (("left", "-", .3), ("right", "", -.3)):
        text = text.replace(fr'\"foredeck\"', fr'\"{side}\"', 1)
        text = text.replace(' 0 0 .8 1', f' {offset} 0 .8 1', 1)
        for old, new, dz in (("foredeck", side, 0), ("rear", "aft-"+side, .4)):
            text = text.replace(f'wheel.part "{old}"\n  wheel.mount {sign}0.59 -.01 0',
                                f'wheel.part "{new}"\n  wheel.mount {sign}0.29 -.01 {dz}')
    text = text.replace('380 0', '1800 0', 1).replace('380 0', '650 0', 1)
    start = text.index('object 5 ')
    end = text.index('object 10 ')
    wall = text[start:end].replace('5 "Rolling cargo buffer"', '10100 "Full impact wall"')
    wall = wall.replace('dynamic box', 'static box').replace('0.48 0.33 0.26', '1.6 0.53 0.12')
    wall = wall.replace('0 0.33 -2.45', '0 0.53 -1.95')
    wall = wall.replace('  script.0.properties ' + wall.split('  script.0.properties ')[1].splitlines()[0],
                        '  script.0.properties ' + json.dumps('{"cover":{"entity":"9"},"carrier":{"entity":"3"}}'))
    result = text[:start] + wall + text[end:]
    if ('object 10100 "Full impact wall"' not in result or result.count('wheel.mount ') != 4
            or 'wheel.part "foredeck"' in result or 'wheel.part "rear"' in result
            or '380 0' in result or 'object 9 "Independent' not in result):
        raise ValueError("Parcel Tug scene layout changed")
    return result


def generate(folder, baker):
    folder.mkdir(parents=True)
    shutil.copytree(TUG / "Assets", folder / "Assets",
                    ignore=shutil.ignore_patterns("frame.judasdeform", "bay.js"))
    shutil.copyfile(HERE / "cart.js", folder / "Assets/Scripts/bay.js")
    (folder / "Scenes").mkdir()
    (folder / "Scenes/bay.judas").write_text(scene())
    project = folder / "Parking.judasproj"
    project.write_text((TUG / "Parcel_Tug.judasproj").read_text().replace("Parcel Tug Bay", "Parcel Cart Parking"))
    source = folder / "cart.source"
    source.write_text(partition())
    with tempfile.TemporaryDirectory() as tmp:
        out = folder / "Assets/Materials/frame.judasdeform"
        cover = Path(tmp) / "cover.judasdeform"
        subprocess.run([baker, "panel", cover, folder / "Assets/Models/service-cover.obj",
                        "5", "4", "1", "d98a53f4dafa5b279aeb077c90187a7c"], check=True)
        if cover.read_bytes() != (out.parent / cover.name).read_bytes():
            raise ValueError("service cover differs from the public cook")
        for i in range(2):
            base = Path(tmp) / f"partition{i}.judasdeform"
            cooked = Path(tmp) / f"hull{i}.judasdeform"
            subprocess.run([baker, "partition", base, source], check=True)
            subprocess.run([baker, "connected-hull", cooked, base], check=True)
            if not i:
                shutil.copyfile(cooked, out)
            elif out.read_bytes() != cooked.read_bytes():
                raise ValueError("non-repeatable cart cook")
    return project


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--baker", type=Path, default=Path("build/judas_deformable_bake"))
    args = parser.parse_args()
    print(generate(args.folder, args.baker))
