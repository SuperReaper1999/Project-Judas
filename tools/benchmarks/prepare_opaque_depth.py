#!/usr/bin/env python3
"""Generate ordinary 3D Judas projects for the opaque depth comparison.

Every plane fills the same field of view, back to front. The two 9x6 cases
have identical triangles, tints and motion. Only mesh sharing changes.
"""
import argparse
import hashlib
from pathlib import Path

# Columns, rows, planes. Extra sizes bracket the cost of an individual draw.
GRIDS = {'layers': (9, 6, 8), 'distinct': (9, 6, 8),
         'fine': (16, 9, 8), 'mid': (12, 8, 8), 'wide': (6, 4, 12)}
CAMERA = """import {world} from 'judas';
export default class {
    constructor() { this.state={time:0}; }
    fixedUpdate(dt) { this.state.time+=dt; }
    presentationUpdate() {
        world.setView({position:{x:.05*Math.sin(this.state.time), y:0,z:0},rotation:{w:1,x:0,y:0,z:0}},60,{near:.1,far:50});
    }
}
"""
PANEL = """v -.5 -.5 0
v .5 -.5 0
v .5 .5 0
v -.5 .5 0
f 1 2 3
f 1 3 4
"""


def prepare(root, name):
    cols, rows, planes = GRIDS[name]
    project = root / name
    project.mkdir()
    assets = project / 'Assets'
    assets.mkdir()
    (project / 'Scenes').mkdir()

    def asset(filename, kind, data):
        identity = hashlib.sha256(f'{name}/{filename}'.encode()).hexdigest()[:32]
        (assets / filename).write_text(data)
        (assets / (filename + '.judasmeta')).write_text(
            f'JudasAssetMeta 1\nid "{identity}"\ntype {kind}\nsource "Assets/{filename}"\n')
        return identity

    camera = asset('layers.js', 'script', CAMERA)
    meshes = {}
    objects = []
    for layer in range(planes):
        distance = planes + 3 - layer
        width, height = distance * 2.10 / cols, distance * 1.19 / rows
        for y in range(rows):
            for x in range(cols):
                index = 10 + len(objects)
                key = layer % 2 if name == 'layers' else index
                if key not in meshes:
                    meshes[key] = asset(f'panel{key}.obj', 'mesh', f'# {key}\n{PANEL}')
                if (cols, rows) == (9, 6):
                    rgb = (.11 + .07 * x, .09 + .08 * y, .78 - .081 * layer)
                else:
                    rgb = (.11 + .70 * x / cols, .09 + .49 * y / rows, .78 - .64 * layer / planes)
                objects.append(f'''object {index} "Panel {index}"
  position {(x - (cols - 1) * .5) * width} {(y - (rows - 1) * .5) * height} {-distance}
  rotation 1 0 0 0
  scale {width * .99} {height * .99} 1
  render mesh
  render.half-extents .5 .5 .5
  render.radius .5
  render.alpha 1
  render.secondary-color .5 .5 .5
  render.secondary-alpha 1
  render.mesh-asset "{meshes[key]}"
  render.texture-asset ""
  render.color {rgb[0]} {rgb[1]} {rgb[2]}
end
''')
    (project / 'Scenes/Survey.judas').write_text(f'''JudasScene 3
settings
  name "Coverage {name}"
  world-origin 0 0 0
  sun-direction -0.28 0.59 0.76
  sun-color 1.18 1.10 .95
  ambient .36 .4 .49
  background-color .45 .72 .92
  fidelity-policy none
  next-id {10 + len(objects)}
end
object 1 "Traverse"
  position 0 0 0
  rotation 1 0 0 0
  scale 1 1 1
  scripts 1
  script.0.id 1
  script.0.asset "{camera}"
  script.0.enabled true
  script.0.properties "{{}}"
end
''' + ''.join(objects))
    (project / f'{name}.judasproj').write_text(fr'''JudasProject 1
name "Coverage {name}"
startup-scene "Scenes/Survey.judas"
assets-dir "Assets"
scenes-dir "Scenes"
saves-dir "Saves"
basic-water "false"
water-swimming "false"
save-identity "{hashlib.sha256(name.encode()).hexdigest()}"
input-map "1 2 \"wide\" 0 1 \"key:G\" 1 0 \"hold\" 0 1 \"key:H\" 1 0"
''')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir(parents=True)
    for name in GRIDS:
        prepare(args.out, name)
    for height in (720, 1080):
        (args.out / f'{height}.txt').write_text(
            'FRAMES 285\nPRESENT_ALL\nFRAME_SECONDS 0.016666667\nLOG_EVERY 0\n'
            f'EXPECT_VIEWPORT {height * 16 // 9} {height} 48\n')


if __name__ == '__main__':
    main()
