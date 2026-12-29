"""Generate a self-contained three-lane bench project in a fresh directory."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
IDS = {
    "sleeve.obj": "005365d188dd46b98216fb4f0d875a12",
    "crate.judasdeform": "beaa380105194854803e7aa8dab94ea8",
    "control.judasdeform": "5f917615b0dd470a9335890a91a8cd51",
    "tag.judasdeform": "3d6bf17e2f7046f3b21b9f960331e812",
    "observe.js": "adbb65ccdbac4fe5a912a44175a1cedb",
    "clip.js": "97315b64ee5d4384ae81519b51013fc0",
}


def sleeve():
    # Three rectangular rings. Shared mid-height positions span the joint.
    lines = ["o Sleeve"]
    for y in (-.4, 0, .4):
        for x, z in ((-.4, .3), (.4, .3), (.4, -.3), (-.4, -.3)):
            lines.append(f"v {x} {y} {z}")
    for start in (1, 5):
        for i in range(4):
            a, b = start+i, start+(i+1) % 4
            lines.extend((f"f {a} {b} {a+4}", f"f {a+4} {b} {b+4}"))
    return "\n".join(lines + ["f 1 3 2", "f 1 4 3", "f 9 10 11", "f 9 11 12", ""])


def script(name, **bindings):
    refs = {k: {"entity": str(v)} for k, v in bindings.items()}
    return f'''  scripts 1
  script.0.id 1
  script.0.asset "{IDS[name]}"
  script.0.enabled true
  script.0.properties {json.dumps(json.dumps(refs, separators=(',', ':')))}
'''


def box(index, name, position, half, color, extra="", body=""):
    physics = f'''  body {body} box
  body.half-extents {half}
  body.radius .5
  body.mass 19.2
  body.friction .55
  body.restitution 0
  body.initial-velocity 0 0 0
  body.managed false
  body.compound-count 0
''' if body else ""
    return f'''object {index} "{name}"
{extra}{physics}  render box
  render.half-extents {half}
  render.radius .5
  render.color {color}
  render.alpha 1
  render.secondary-color .8 .8 .8
  render.secondary-alpha 1
  render.mesh-asset ""
  render.texture-asset ""
  position {position}
  rotation 1 0 0 0
  scale 1 1 1
end

'''


def material(name, density, mounts="0"):
    return f'''  deformable.asset "{IDS[name+'.judasdeform']}"
  deformable.enabled "1"
  deformable.selfContact "0"
  deformable.substeps "4"
  deformable.iterations "6"
  deformable.collisionLayer "0"
  deformable.collisionMask "18446744073709551615"
  deformable.airVelocity "0 0 0"
  deformable.attachments {json.dumps(mounts)}
  deformable.material.density "{density}"
  deformable.material.stretchCompliance "1e-06"
  deformable.material.shearCompliance "1e-05"
  deformable.material.bendCompliance "0.001"
  deformable.material.volumeCompliance "1e-07"
  deformable.material.damping "0.4"
  deformable.material.thickness "0.012"
  deformable.material.friction "0.55"
  deformable.material.airDrag "0"
  deformable.material.yieldStrain "0"
  deformable.material.plasticRate "0"
  deformable.material.maximumPlasticStrain "0.4"
'''


def scene(limit):
    text = '''JudasScene 3
settings
  name "Workshop Drop"
  world-origin 0 0 0
  sun-direction -.4 .8 .5
  sun-color 1 .97 .9
  ambient .32 .35 .40
  background-color .08 .13 .18
  fidelity-policy none
  next-id 40
end

object 1 "Gravity"
  gravity uniform 9.81
  gravity.region box 100 100 100
  position 0 0 0
  rotation 1 0 0 0
  scale 1 1 1
end

'''
    monitor = script("observe.js", rigid=3, control=4, crate=5, tag=6)
    text += box(2, "Packing bench", "0 -.1 0", "2.3 .1 1", ".21 .26 .29", monitor, "static")
    text += box(3, "Rigid", "-1.12 .72 0", ".4 .4 .3", ".74 .34 .14", body="dynamic")
    text += box(4, "Connected", "0 .72 0", ".4 .4 .3", ".12 .54 .56", material("control", 50))
    text += box(5, "Sleeved", "1.12 .72 0", ".4 .4 .3", ".2 .42 .82", material("crate", 50))
    tag = script("clip.js") + material("tag", 1, '1 "top" 1 5 "" 0 -.08 .34 1')
    tag += '  deformable.attachmentMounts ' + json.dumps('1 "top" "part-1" 0') + '\n'
    if limit:
        tag += '  deformable.attachmentLimits ' + json.dumps(f'1 "top" {limit} 0') + '\n'
    text += box(6, "Packing slip", "1.12 .84 .34", ".14 .08 .01", "1 .74 .04", tag)
    for i, x in enumerate((-.56, .56)):
        text += box(7+i, "Lane line", f"{x} .001 0", ".009 .001 .99", ".8 .8 .7")
    return text.rstrip()+"\n"


def author(tool, root, limit):
    assets = root/"Assets"
    root.mkdir()
    assets.mkdir()
    (root/"Scenes").mkdir()
    (assets/"sleeve.obj").write_text(sleeve())
    subprocess.run([tool, "cook", assets], check=True)
    for name, key in IDS.items():
        kind = {"js": "script", "obj": "mesh", "judasdeform": "deformable"}[name.split(".")[-1]]
        if kind == "script":
            shutil.copyfile(HERE/name, assets/name)
        (assets/(name+".judasmeta")).write_text(
            f'JudasAssetMeta 1\nid "{key}"\ntype {kind}\nsource "Workshop Drop"\n')
    (root/"Scenes/drop.judas").write_text(scene(limit))
    (root/"drop.judasproj").write_text(r'''JudasProject 1
name "Workshop Drop"
startup-scene "Scenes/drop.judas"
assets-dir "Assets"
scenes-dir "Scenes"
saves-dir "Saves"
input-map "1 2 \"save\" 0 1 \"key:K\" 1 0 \"load\" 0 1 \"key:L\" 1 0"
''')


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tool", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--unlimited", action="store_true")
    args = parser.parse_args()
    author(args.tool, args.directory, 0 if args.unlimited else 3)
