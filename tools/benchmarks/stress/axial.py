"""Derive comparison inputs in a fresh directory. Never edit a frozen project."""
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys

from prepare import inventory

ROOT = Path(__file__).resolve().parents[3]
CAMERA = """import {world} from 'judas';
export default class View {
 presentationUpdate(){world.setView({position:{x:0,y:19,z:24},rotation:{x:-.316,y:0,z:0,w:.948758}},65,{near:.08,far:350});}
}
"""


def loose(src, dest, kind):
    """Keep even the render meshes unchanged to isolate the collision choice."""
    path = Path(json.loads(src.read_text())['data']['startupScene'])
    if not (src.parent / path).resolve().is_relative_to(src.parent.resolve()):
        raise ValueError('scene must belong to the input project')
    data = json.loads((src.parent / path).read_text())
    ids = []
    for obj in data['data']['objects']:
        if obj['id'] < 5000:
            continue
        ids.append(obj['id'])
        fields = obj['fields']
        if (fields['body']['shape']['symbol'] != 'hull' or
                fields['body.radius'] != .3 or fields['body.half-extents'][1] != .3):
            raise ValueError('expected the original 0.6 m cooked cylinder comparison')
        fields['body']['shape']['symbol'] = kind
        del fields['body.collision-asset']
        if kind == 'capsule':
            fields['body.half-extents'][1] = .15
            fields['body.radius'] = .15
    if ids != list(range(5000, 6024)):
        raise ValueError('loose-piece order controls the impulse schedule')
    shutil.copytree(src.parent, dest)
    (dest / path).write_text(json.dumps(data))
    return dest / src.name


def performers(root, build, *, free_neck=False):
    generator = [sys.executable, '-B', ROOT/'tests/recovery_lab/generate.py', root]
    if not free_neck:
        generator.append('--passive-neck')
    subprocess.run(generator, check=True)
    subprocess.run([build/'judas_model_import_cli', '--recipe',
                    root/'Imports/performer.judasimport'], check=True)
    (root/'Assets/scripts/lab.js').write_text(CAMERA)
    header, actor = (root/'Scenes/studio.judas').read_text().split('object 10 "Performer"')
    header = header.replace('next-id 100', 'next-id 2000')
    actor = actor.replace('ragdoll.play-on-start false', 'ragdoll.play-on-start true')
    actor = actor.replace('animation.clip "Rise"', 'animation.clip "Idle"')
    actor = ''.join(line for line in actor.splitlines(True)
                    if not line.startswith(('  motor.', '  ragdoll.physical-animation ')))
    for k in (2, 3, 5, 6, 8, 9, 11, 12):
        key = f'ragdoll.bone.{k}.'
        x, y, z = map(float, re.search(re.escape(key)+r'half-extents (.*)', actor)[1].split())
        radius = min(x, z)
        actor = actor.replace(key+'shape 0', key+'shape 2')
        actor = actor.replace(key+'radius 0.05', key+f'radius {radius}')
        actor = re.sub(re.escape(key)+r'half-extents .*', key+f'half-extents {x} {y-radius} {z}', actor)
    actor = actor.replace('ragdoll.bone.1.shape 0', 'ragdoll.bone.1.shape 1')
    actor = actor.replace('ragdoll.bone.1.radius 0.05', 'ragdoll.bone.1.radius 0.1')
    for name in ('separated', 'pile'):
        text = header
        for i in range(100):
            if name == 'separated':
                x, y, z = (i % 10 - 4.5)*3.9, .4, (i//10 - 4.5)*3.9
            else:
                x, y, z = (i % 5 - 2)*1.95, .4 + 2.1*(i//25), (i//5 % 5 - 2)*.56
            part = actor.replace('position 0 -0.845 0', f'position {x} {y} {z}')
            if i:
                part = re.sub(r'  scripts 1\n(  script\.0\..*\n)+', '', part)
            text += f'object {10+i} "Performer {i}"'+part+'\n'
        scene = f'Scenes/{name}.judas'
        (root/scene).write_text(text)
        project = json.loads((root/'lab.judasproj').read_text())
        project['data'].update(startupScene=scene, exportScenes=[scene])
        (root/(name+'.judasproj')).write_text(json.dumps(project))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('build', type=Path)
    ap.add_argument('out', type=Path)
    ap.add_argument('--cooked', type=Path, help='optional original 1024 cooked-cylinder project')
    ap.add_argument('--free-neck', action='store_true',
                    help='reproduce the original unconstrained neck for historical comparisons')
    args = ap.parse_args()
    out = args.out.resolve()
    cases = {}
    if args.cooked:
        src = args.cooked.resolve()
        if out.is_relative_to(src.parent):
            ap.error('use a separate output directory')
        inventory(src.parent)
    out.mkdir(parents=True)
    if args.cooked:
        cases['cylinders'] = dict(project=str(src), track=5000, pulse=True)
        for kind in ('cylinder', 'capsule'):
            dest = loose(src, out/kind, kind)
            cases[kind] = dict(project=str(dest), track=5000, pulse=True)
    performers(out/'rig', args.build.resolve(), free_neck=args.free_neck)
    for name in ('separated', 'pile'):
        cases[name] = dict(project=str(out/'rig'/(name+'.judasproj')), track=10, pulse=False)
    for case in cases.values():
        case['files'] = inventory(Path(case['project']).parent)
    (out/'cases.json').write_text(json.dumps(cases, indent=2)+'\n')


if __name__ == '__main__':
    main()
