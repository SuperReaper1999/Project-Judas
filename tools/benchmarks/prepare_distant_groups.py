#!/usr/bin/env python3
"""Make an independent, redistributable Judas 3D project for submission tests.

A moving camera drives down a lane then rises above the cargo stacks. Each
container has its own dimensions and rib spacing. Lane markings and posts
share a mesh, and some stacks are mirrored. All cast ordinary sun shadows.
"""
import argparse
import hashlib
import random
from pathlib import Path


CAMERA = """import {world} from 'judas';
export default class Survey {
    constructor() { this.state = {time: 0}; }
    fixedUpdate(dt) { this.state.time += dt; }
    presentationUpdate() {
        const t = this.state.time;
        const u = Math.min(1, Math.max(0, (t - 3.5) / 2));
        const rise = u*u*(3 - 2*u);
        const pitch = -.045 - .79*rise;
        const yaw = -.4*rise + .035*Math.sin(1.1*t);
        const cp = Math.cos(pitch/2), sp = Math.sin(pitch/2);
        const cy = Math.cos(yaw/2), sy = Math.sin(yaw/2);
        world.setView({
            position: {x:.6*Math.sin(t) - 20*rise, y:2.1 + 58*rise, z:7 - 6*t},
            rotation: {w:cy*cp, x:cy*sp, y:sy*cp, z:-sy*sp}
        }, 65, {near:.1, far:260});
    }
}
"""


def box(x, y, z, w, h, d):
    lines = []
    for side in (-1, 1):
        for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            lines.append(f'v {x+a*w/2:.5f} {y+b*h/2:.5f} {z+side*d/2:.5f}\n')
    faces = ((1, 4, 3, 2), (5, 6, 7, 8), (2, 3, 7, 6),
             (1, 5, 8, 4), (3, 4, 8, 7), (1, 2, 6, 5))
    lines.append('vn 0 0 -1\nvn 0 0 1\nvn 1 0 0\nvn -1 0 0\nvn 0 1 0\nvn 0 -1 0\n')
    for n, face in enumerate(faces, -6):
        a, b, c, last = (f'{v-9}//{n}' for v in face)
        lines.append(f'f {a} {b} {c}\nf {a} {c} {last}\n')
    return ''.join(lines)


def container(rng):
    width = rng.uniform(2.36, 2.44)
    depth = rng.uniform(5.85, 6.07)
    body = box(0, 1.25, 0, width, 2.5, depth)
    for i in range(6):
        x = (i - 2.5) * (width - .14) / 6
        body += box(x, 1.25, depth/2 + .023, rng.uniform(.07, .14), 2.38, .046)
    for x in (-1, 1):
        body += box(x * (width/2 + .018), 2.39, 0, .036, .13, depth)
        for i in range(-3, 4):
            body += box(x * (width/2 + .016), 1.2, i*depth/7.4, .032, 2.25, .12)
    return body


def prepare(project):
    project.mkdir(parents=True)
    assets = project / 'Assets'
    assets.mkdir()
    (project / 'Scenes').mkdir()
    objects = []

    def asset(name, kind, contents):
        key = hashlib.sha256(f'Freight/{name}'.encode()).hexdigest()[:32]
        (assets / name).write_text(contents)
        (assets / (name + '.judasmeta')).write_text(
            f'JudasAssetMeta 1\nid "{key}"\ntype {kind}\nsource "Assets/{name}"\n')
        return key

    def place(mesh, colour, x, y, z, sx=1, sy=1, sz=1):
        index = len(objects) + 10
        objects.append(f'''object {index} "Freight {index}"
  position {x:.5f} {y:.5f} {z:.5f}
  rotation 1 0 0 0
  scale {sx} {sy} {sz}
  render mesh
  render.half-extents .5 .5 .5
  render.radius .5
  render.alpha 1
  render.secondary-color .5 .5 .5
  render.secondary-alpha 1
  render.mesh-asset "{mesh}"
  render.texture-asset ""
  render.color {colour}
end
''')

    rng = random.Random(412)
    camera = asset('survey.js', 'script', CAMERA)
    unit = asset('unit.obj', 'mesh', box(0, 0, 0, 1, 1, 1))
    place(unit, '.24 .28 .31', 0, -.1, -75, 190, .2, 215)
    for side in (-1, 1):
        for row in range(26):
            place(unit, '1 .74 .12', 2.7*side, .004, -6*row, .14, .008, 4)
            place(unit, '.94 .54 .13', 3.25*side, .43, -6*row, .13, .86, .13)
    paints = ['.81 .18 .07', '.66 .26 .11', '.93 .72 .38', '.14 .29 .51',
              '.1 .4 .4', '.07 .22 .32', '.74 .77 .74', '.39 .46 .49']
    for row in range(20):
        for col in range(-12, 13):
            if not col or row % 6 == 5:
                continue
            for level in range(rng.randint(1, 4)):
                mesh = asset(f'stack{row}_{col}_{level}.obj', 'mesh', container(rng))
                place(mesh, rng.choice(paints), 3*col + (2 if col > 0 else -2),
                      level*2.5, -7.9*row, -1 if rng.randrange(15) == 0 else 1)

    (project / 'Scenes/Freight.judas').write_text(f'''JudasScene 3
settings
  name "Freight terminal"
  world-origin 0 0 0
  sun-direction -.84 .68 .51
  sun-color 1.18 1.10 .94
  ambient .4 .45 .53
  background-color .47 .72 .89
  fidelity-policy none
  next-id {len(objects)+10}
end
object 1 "Survey"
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
    (project / 'Freight.judasproj').write_text(f'''JudasProject 1
name "Freight terminal"
startup-scene "Scenes/Freight.judas"
assets-dir "Assets"
scenes-dir "Scenes"
saves-dir "Saves"
basic-water "false"
water-swimming "false"
save-identity "{hashlib.sha256(b'Freight terminal').hexdigest()}"
''')
    for height in (720, 1080):
        (project / f'{height}.txt').write_text(
            'FRAMES 520\nPRESENT_ALL\nFRAME_SECONDS 0.016666667\nLOG_EVERY 0\n'
            f'EXPECT_VIEWPORT {height*16//9} {height} 48\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    prepare(parser.parse_args().out)
