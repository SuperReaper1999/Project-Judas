"""Generate a broader-shouldered civilian and exercise its bounded brace in Play."""
import argparse
import base64
import copy
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess
import sys

import numpy as np

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
ARMS = {'Shoulder': 'UpperArm', 'Elbow': 'Forearm', 'Palm': 'Hand'}


def broaden(model, scene):
    """Move both arm chains out 3 cm, including both skin palettes and vertex binds."""
    gltf = json.loads(model.read_text())
    buffer = gltf['buffers'][0]
    data = bytearray(base64.b64decode(buffer['uri'].split(',')[1]))

    def view(index):
        acc = gltf['accessors'][index]
        block = gltf['bufferViews'][acc['bufferView']]
        assert block['buffer'] == 0 and 'byteStride' not in block
        width = {'VEC3': 3, 'VEC4': 4, 'MAT4': 16}[acc['type']]
        dtype = {5126: '<f4', 5123: '<u2'}[acc['componentType']]
        start = block.get('byteOffset', 0) + acc.get('byteOffset', 0)
        return np.ndarray((acc['count'], width), dtype, data, start)

    nodes = gltf['nodes']
    shift = np.zeros(len(nodes))

    def move_chain(i, dx):
        shift[i] = dx
        for child in nodes[i].get('children', []):
            move_chain(child, dx)

    for side, dx in [('A', -.03), ('B', .03)]:
        for old, new in ARMS.items():
            i, = [i for i, node in enumerate(nodes) if node['name'] == old + side]
            if old == 'Shoulder':
                nodes[i]['translation'][0] += dx
                move_chain(i, dx)
            nodes[i]['name'] = new + side
            scene = scene.replace('"'+old+side+'"', '"'+new+side+'"')
    # Translation-only bind, with different joint order in each skin.
    for skin in gltf['skins']:
        view(skin['inverseBindMatrices'])[:, 12] -= shift[skin['joints']]
    for node in nodes:
        if 'mesh' not in node:
            continue
        palette = shift[gltf['skins'][node['skin']]['joints']]
        for primitive in gltf['meshes'][node['mesh']]['primitives']:
            attrs = primitive['attributes']
            position = view(attrs['POSITION'])
            position[:, 0] += (palette[view(attrs['JOINTS_0'])] * view(attrs['WEIGHTS_0'])).sum(axis=1)
            acc = gltf['accessors'][attrs['POSITION']]
            acc.update(min=position.min(axis=0).tolist(), max=position.max(axis=0).tolist())
    # Give the reduced arm a longer reach without changing the trunk,
    # leg, or opposite arm keys. The imported drives still supply all motion.
    back, = [a for a in gltf['animations'] if a['name']=='BackRise']
    recipe_path = model.parents[1]/'Imports/performer.judasimport'
    recipe = json.loads(recipe_path.read_text())
    times = copy.deepcopy(gltf['accessors'][back['samplers'][0]['input']])
    block = copy.deepcopy(gltf['bufferViews'][times['bufferView']])
    keys = np.frombuffer(data, '<f4', times['count'], block['byteOffset']).copy()
    assert abs(keys[1]-.5)<1e-6
    keys[1] = 15/60
    times['bufferView'] = len(gltf['bufferViews'])
    block['byteOffset'] = len(data)
    gltf['bufferViews'].append(block)
    gltf['accessors'].append(times)
    data = data + keys.tobytes()
    buffer['byteLength'] = len(data)
    for side in 'AB':
        clip = copy.deepcopy(back)
        clip['name'] = 'Reach'+side
        for channel in clip['channels']:
            if nodes[channel['target']['node']]['name'] in ['UpperArm'+side,'Forearm'+side,'Hand'+side]:
                clip['samplers'][channel['sampler']]['input'] = len(gltf['accessors'])-1
        gltf['animations'].append(clip)
        recipe['clips'].append(dict(name=clip['name'], sourceClip=clip['name'], loop=False, events=[]))
    recipe_path.write_text(json.dumps(recipe))
    buffer['uri'] = 'data:application/octet-stream;base64,' + base64.b64encode(data).decode()
    model.write_text(json.dumps(gltf))
    assert scene.count('ragdoll.bone.0.mass 32\n') == 1
    return scene.replace('ragdoll.bone.0.mass 32\n', 'ragdoll.bone.0.mass 34\n')


def prepare(build, root):
    lab = root/'lab'
    subprocess.run([sys.executable, '-B', HERE/'generate.py', lab, 'fall'], check=True)
    (lab/'Assets/scripts/lab.js').write_text((HERE/'civilian.js').read_text())
    path = lab/'Scenes/studio.judas'
    path.write_text(broaden(lab/'Sources/performer.gltf', path.read_text()))
    with (root/'import.log').open('w') as stream:
        subprocess.run([build/'judas_model_import_cli', '--recipe', lab/'Imports/performer.judasimport'],
                       stdout=stream, stderr=subprocess.STDOUT, check=True, timeout=180)
    return lab


def run(build, lab, folder, graphics, size, cold=False, save=None, shots=()):
    kind = 'cold' if cold else 'fresh'
    route = folder/(kind+'.route')
    frames = 560 if cold else 680
    commands = [f'FRAMES {frames}', 'FRAME_SECONDS 0.016666667',
                'EXPECT_VIEWPORT '+size.replace('x', ' ')+' 30']
    if cold:
        commands.extend(['LOAD_SLOT test-civilian 2', 'WAIT_SERVICES save 30000 2'])
    elif save:
        commands.extend([f'SAVE_SLOT test-civilian {save}', f'WAIT_SERVICES save 30000 {save+15}'])
    commands.extend(f'SCREENSHOT {frame} {folder}/{frame}.png' for frame in shots)
    route.write_text('\n'.join(commands)+'\n')
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', JUDAS_ENGINE_ROOT=str(ROOT),
               JUDAS_GRAPHICS=graphics, JUDAS_WINDOW_SIZE=size, JUDAS_TEST_SCRIPT=str(route),
               XDG_DATA_HOME=str(folder/'data'), XDG_CONFIG_HOME=str(folder/'config'),
               XDG_CACHE_HOME=str(lab.parent/'cache'), XDG_STATE_HOME=str(folder/'state'))
    log = folder/(kind+'.log')
    with log.open('w') as stream:
        subprocess.run([build/'judas', lab/'lab.judasproj'], cwd=ROOT, env=env,
                       stdout=stream, stderr=subprocess.STDOUT, check=True, timeout=180)
    return log


def configure(lab, scene, a, b, adapt=True, moving=False, obstacle=False):
    options = dict(A=a, B=b, adapt=adapt, moving=moving, obstacle=obstacle)
    scene = scene.replace('script.0.properties "{}"', 'script.0.properties '+json.dumps(json.dumps(options)))
    if obstacle:
        post = scene[scene.index('object 1 "Floor"'):scene.index('object 3 "Uniform gravity"')]
        post = post.replace('1 "Floor"', '2 "Bench leg"').replace('0 -0.3 0', '1.5 0.32 0.70')
        post = post.replace('25 0.3 25', '0.04 0.32 0.07').replace('0.18 0.23 0.30', '0.74 0.37 0.1')
        scene = scene.replace('object 10 "Performer"', post+'object 10 "Performer"')
    (lab/'Scenes/studio.judas').write_text(scene)


def read_log(path, graphics, cold):
    text = path.read_text()
    assert ('[Graphics] created '+{'opengl':'OpenGL','vulkan':'Vulkan'}[graphics]) in text, path
    if cold:
        assert text.count('JS: restored ') == 1, path
        text = text[text.index('JS: restored '):]
    rows = {}
    for line in text.splitlines():
        if line.startswith('JS: '):
            key, _, value = line[4:].partition(' ')
            rows.setdefault(key, []).append(json.loads(value))
    return rows


def verify(rows, side, refusal, cold, *, committed=False):
    if not cold:
        fall = rows['fall']
        assert len(fall) >= 18 and all(p[5]>4 and p[6]<.12 and p[7]<.45 for p in fall[-18:])
        assert fall[-1][4] >= .75
        if 'start' in rows:
            clip = 'Reach'+side if rows['trial'][0]['adapt'] else 'BackRise'
            assert rows['start'] == [[fall[-1][0],side,'B' if side=='A' else 'A',clip]]
            assert min(p[-1] for p in fall[-4:])>.02 and rows['initial'][0][0]=='ready'
            assert math.dist(fall[-1][1:4], rows['pivot'][0][1:]) < .015
    else:
        restored, = rows['restored']
        assert restored['weak'] == side and restored['rest'] >= 18
    rise = rows.get('rise', [])
    # Drive observations are transient. A restored controller sees no previous
    # solve until the first fixed step has run. Contact impulses are persisted.
    if cold:
        assert rise[0][9] == []
    solved = rise[1:] if cold else rise
    for k, up, l, h, left, right, x, y, z, drives in solved:
        torque = dict(drives)
        assert len(torque) == 4
        for arm in 'AB':
            for prefix, cap in [('upper',310),('lower',230)]:
                assert 0 <= torque[prefix+arm] <= cap*(.55 if arm==side else 1)+.01
    result = {}
    if rise:
        result['peak_weak_Nm'] = {key:max(dict(row[9])[key+side] for row in solved)
                                  for key in ('upper','lower')}
    pivot = rows.get('pivot', [])
    if pivot:
        steps = [math.dist(a[1:],b[1:]) for a,b in zip(pivot,pivot[1:])]
        result['peak_step_m'] = max(steps)
        assert max(steps) < .06
    if refusal:
        assert 'motor' not in rows and 'returnCheck' not in rows
        release, = rows['release']
        assert release[1] == refusal, release
        assert len(rows['passive']) >= 2
        for t, mode, torques in rows['passive']:
            assert mode == 'passive' and torques and not any(torques)
        if refusal == 'hand-blocked':
            assert 'admit' not in rows and rows['sweep']==[[75,'hand-blocked']]
        if refusal == 'strength':
            assert not rise and 'start' not in rows
        if refusal == 'support':
            motion, = rows['moving']
            assert motion[1] == 'kinematic' and motion[2] > .3
        result['refusal'] = release
        return result
    assert 'release' not in rows
    if committed:
        assert cold and restored['admitted'] and restored['loaded'] == 4
        assert 'admit' not in rows
        decision = 'restored'
    else:
        decision, = rows['admit']
        assert decision[1:3] == ['ready','B' if side=='A' else 'A']
        k = decision[0]
        if not cold:
            assert all(r[3 if side=='A' else 2]>.1 for r in rise[k-4:k])
        else:
            assert 0 < restored['loaded'] < 4 and not restored.get('admitted')
    assert rows['returnCheck'] == [[rise[-1][0],'ready']]
    assert len(rise)>=24 and all(r[1]>.985 and min(r[4:6])>0 for r in rise[-24:])
    motor = rows['motor']
    assert len(motor)>96 and all(p[4] for p in motor[2:])
    assert all(p[5]=='Walk' for p in motor[23:94])
    travel = motor[22][3]-motor[-1][3]
    assert travel>.9
    poses = {row[0]:row[1:] for row in pivot}
    first = motor[0][0]
    step = math.dist(poses[first-1], poses[first])
    assert first == rise[-1][0]+1 and step < .001
    result.update(admission=decision, motor_tick=first, handover_m=step, walk_m=travel)
    return result


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build',type=Path)
    parser.add_argument('output',type=Path)
    parser.add_argument('--graphics',choices=['opengl','vulkan'],default='opengl')
    parser.add_argument('--size',choices=['1280x720','1920x1080'],default='1280x720')
    args = parser.parse_args()
    if not __debug__:
        parser.error('Run without Python optimization so verification is enabled')
    build, root = args.build.resolve(), args.output.resolve()
    root.mkdir(parents=True)
    lab = prepare(build,root)
    scene = (lab/'Scenes/studio.judas').read_text()
    paths = [build/'judas',build/'judas_model_import_cli',lab/'Assets/models/performer.judasmodel',
             HERE/'civilian.js', HERE/'civilian.py']
    report = {'graphics':args.graphics, 'size':args.size, 'sha256':{p.name:digest(p) for p in paths}}
    traces = {}
    cases = [
        ('weakA', .55, 1, None),
        ('weakB', 1, .55, None),
        ('controlA', .55, 1, 'timeout'),
        ('controlB', 1, .55, 'lost-palm'),
        ('neither', .55, .6, 'strength'),
        ('below', .5, 1, 'strength'),
        ('moving', .55, 1, 'support'),
        ('post', .55, 1, 'hand-blocked'),
    ]
    for name, a, b, refusal in cases:
        folder = root/name
        folder.mkdir()
        side = 'A' if a<b else 'B'
        configure(lab, scene, a, b, adapt=not name.startswith('control'),
                  moving=name=='moving', obstacle=name=='post')
        # Fresh saves land after two loaded samples on either side. Also
        # restore a committed rise before the separate support-loss event.
        save = {'weakA':187, 'weakB':175, 'moving':196}.get(name)
        for cold in [False,True] if save else [False]:
            shots = [177] if refusal else [102,225,303,455]
            if cold:
                shots = [40] if refusal else [280]
            path = run(build,lab,folder,args.graphics,args.size,cold,save=save,shots=shots)
            rows = read_log(path,args.graphics,cold)
            if not cold:
                assert rows['trial']==[dict(A=a,B=b,adapt=not name.startswith('control'),
                                           moving=name=='moving',obstacle=name=='post')]
            key = name+('_cold' if cold else '')
            report[key] = verify(rows, side, refusal, cold)
            if cold:
                original = traces[name]
                if refusal:
                    assert rows['restored'][0]['admitted'] and rows['release']==original['release']
                else:
                    assert rows['admit']==original['admit']
                    assert rows['motor'][:len(original['motor'])]==original['motor']
                # Compare all overlapping pivot positions and actual solved
                # samples through takeover or refusal, including the palms.
                poses = {p[0]:p[1:] for p in original['pivot']}
                overlaps = [math.dist(p[1:], poses[p[0]]) for p in rows['pivot'] if p[0] in poses]
                assert len(overlaps)>=10 and max(overlaps)<1e-5
                assert original['rise'][-len(rows['rise'])+1:]==rows['rise'][1:]
                report[key]['reload_peak_m'] = max(overlaps)
            else:
                traces[name] = rows
            print(key, report[key], flush=True)
    for side in 'AB':
        adjusted, control = traces['weak'+side], traces['control'+side]
        assert adjusted['fall']==control['fall']
        # Imported clips can differ by a few micrometres before the
        # retimed key. Compare only the press, before either control quits.
        assert max(math.dist(a[1:],b[1:]) for a,b in zip(adjusted['pivot'][:15],
                                                        control['pivot'][:15])) < 1e-5
        delta = max(math.dist(a[6:9],b[6:9]) for a,b in zip(adjusted['rise'][15:120],
                                                           control['rise'][15:120]))
        assert delta>.01
        report['weak'+side]['brace_delta_m'] = delta
    # Leave the disposable project ready to play the first positive case.
    configure(lab, scene, .55, 1)
    (root/'results.json').write_text(json.dumps(report,indent=2)+'\n')


if __name__ == '__main__':
    main()
