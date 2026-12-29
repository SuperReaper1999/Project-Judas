"""SDK recipe -> relocated native game. Requires Pillow, numpy and cbor2."""
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys

import cbor2
import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]


def author(path, segments, bad_index=False):
    """Two independently tessellated material strips with a translating joint."""
    data, views, accessors = bytearray(), [], []

    def stream(rows, kind, fmt='f'):
        data.extend(bytes(-len(data) % 4))
        payload = b''.join(struct.pack('<'+fmt*len(row), *row) for row in rows)
        views.append(dict(buffer=0, byteOffset=len(data), byteLength=len(payload)))
        data.extend(payload)
        accessors.append(dict(bufferView=len(views)-1, componentType=5126 if fmt == 'f' else 5123,
                              count=len(rows), type=kind, min=list(map(min, zip(*rows))),
                              max=list(map(max, zip(*rows)))))
        return len(accessors)-1

    primitives, materials = [], []
    for slot, color in enumerate(([1, .01, .01, 1], [.01, 1, .01, 1])):
        vertices = [(slot*1.2 - 1.1 + i/segments, y, 0)
                    for i in range(segments+1) for y in (-.65, .65)]
        indices = [(i+j,) for i in range(0, segments*2, 2) for j in (0, 2, 1, 1, 2, 3)]
        if bad_index:
            indices[0] = (65535,)
        n = len(vertices)
        attrs = dict(POSITION=stream(vertices, 'VEC3'), NORMAL=stream([(0, 0, 1)]*n, 'VEC3'),
                     JOINTS_0=stream([(0, 0, 0, 0)]*n, 'VEC4', 'H'),
                     WEIGHTS_0=stream([(1, 0, 0, 0)]*n, 'VEC4'))
        primitives.append(dict(attributes=attrs, indices=stream(indices, 'SCALAR', 'H'), material=slot))
        materials.append(dict(name=['Red', 'Green'][slot], doubleSided=True,
                              extensions={'KHR_materials_unlit': {}},
                              pbrMetallicRoughness=dict(baseColorFactor=color, metallicFactor=0)))
    times = stream([(0,), (.5,), (1,)], 'SCALAR')
    values = stream([(0, -.45, 0), (0, .45, 0), (0, -.45, 0)], 'VEC3')
    doc = dict(asset=dict(version='2.0'), scene=0, scenes=[dict(nodes=[0, 1, 2])],
               nodes=[dict(name='Lift'), dict(name='Panels', mesh=0, skin=0), dict(name='Other')],
               skins=[dict(joints=[0]), dict(joints=[2])], meshes=[dict(primitives=primitives)],
               extensionsUsed=['KHR_materials_unlit'], materials=materials,
               accessors=accessors, bufferViews=views,
               buffers=[dict(uri=path.stem+'.bin', byteLength=len(data))])
    if segments == 4:
        doc['animations'] = [dict(name='Rise', samplers=[dict(input=times, output=values)],
                                  channels=[dict(sampler=0, target=dict(node=0, path='translation'))])]
    path.with_suffix('.bin').write_bytes(data)
    path.write_text(json.dumps(doc))
    return doc


def prepare(build, out, env):
    root = out/'project'
    (root/'Assets').mkdir(parents=True)
    (root/'Scenes').mkdir()
    project = root/'Panels.judasproj'
    project.write_text('JudasProject 1\nname "Panels"\nstartup-scene "Scenes/main.judas"\n'
                       'assets-dir "Assets"\nscenes-dir "Scenes"\nsaves-dir "Saves"\n')
    cli = build/'judas_model_import_cli'

    def invoke(*args, ok=True):
        p = subprocess.run([cli, *args], env=env, capture_output=True, text=True, timeout=60)
        if ok:
            assert p.returncode in (0, 2), (args, p.stdout, p.stderr)
        else:
            assert p.returncode == 1, (args, p.stdout, p.stderr)
        return p.stdout+p.stderr

    author(out/'full.gltf', 4)
    invoke('--create', project, out/'full.gltf', 'Assets/panels.judasmodel')
    recipe = root/'Imports/panels.judasimport'
    spec = json.loads(recipe.read_text())
    mid = root/'Sources/mid.gltf'
    low = root/'Sources/low.gltf'
    author(mid, 2)
    author(low, 1)
    spec['skinnedLods'] = [dict(source='Sources/mid.gltf', error=.006),
                          dict(source='Sources/low.gltf', error=.018)]
    recipe.write_text(json.dumps(spec))
    invoke('--recipe', recipe)
    model = root/spec['output']
    original = model.read_bytes()
    assert '"unchanged": true' in invoke('--recipe', recipe)
    archive = cbor2.loads(original)
    assert [len(archive['indices'])]+[sum(x['counts']) for x in archive['skinnedLods']] == [48, 24, 12]
    assert len(archive['faceLocations']) == 16 and len(archive['weights']) == len(archive['vertices'])//56
    assert 'Sources/low.bin' in json.loads(archive['importRecord'])['inputs']
    summary = json.loads(invoke('--inspect', model))
    assert [x['triangles'] for x in summary['skinnedLods']] == [16, 8, 4]
    assert [x['name'] for x in summary['clips']] == ['Rise']

    def reject(label):
        result = invoke('--recipe', recipe, ok=False)
        assert model.read_bytes() == original
        print('rejected', label, re.search(r'"error": (.*)', result)[1])

    # A binary-only edit must invalidate the receipt even with the same recipe
    # and glTF JSON. Restore it and verify that reimport recovers the product.
    binary = low.with_suffix('.bin')
    good = binary.read_bytes()
    source = json.loads(low.read_text())
    index = source['meshes'][0]['primitives'][0]['indices']
    view = source['accessors'][index]['bufferView']
    edited = bytearray(good)
    struct.pack_into('<H', edited, source['bufferViews'][view]['byteOffset'], 65535)
    binary.write_bytes(edited)
    reject('binary dependency')
    binary.write_bytes(good)
    assert '"unchanged": true' in invoke('--recipe', recipe)
    for label in ('hierarchy', 'bind', 'skin', 'material', 'slot', 'index', 'reduction'):
        doc = author(low, 2 if label == 'reduction' else 1, label == 'index')
        if label == 'hierarchy':
            doc['nodes'][0]['name'] = 'WrongJoint'
        if label == 'skin':
            doc['nodes'][1]['skin'] = 1
        if label == 'bind':
            doc['nodes'][0]['translation'] = [0, 1, 0]
        if label == 'material':
            doc['materials'][1]['name'] = 'Blue'
        if label == 'slot':
            doc['meshes'][0]['primitives'][1]['material'] = 0
        low.write_text(json.dumps(doc))
        reject(label)
    author(low, 1)
    for key, value in [('error', .001), ('source', '../full.gltf')]:
        changed = json.loads(json.dumps(spec))
        changed['skinnedLods'][1][key] = value
        recipe.write_text(json.dumps(changed))
        reject(key)
    recipe.write_text(json.dumps(spec))
    for label in ('index', 'range', 'error', 'material', 'joint'):
        bad = cbor2.loads(original)
        if label == 'index':
            bad['lodIndices'][0] = 2**32
        if label == 'range':
            bad['skinnedLods'][0]['counts'][0] = 999
        if label == 'error':
            bad['skinnedLods'][0]['error'] = 0
        if label == 'material':
            bad['parts'][0]['material'] = 2**32
        if label == 'joint':
            bad['weights'][-1][0][0] = 2**32
        path = out/'bad.judasmodel'
        path.write_bytes(cbor2.dumps(bad))
        print('rejected archive', label, invoke('--inspect', path, ok=False).strip())
    assert '"unchanged": true' in invoke('--recipe', recipe)

    ordinary = dict(spec)
    del ordinary['skinnedLods']
    recipe.write_text(json.dumps(ordinary))
    invoke('--recipe', recipe)
    assert 'lodIndices' not in cbor2.loads(model.read_bytes())
    recipe.write_text(json.dumps(spec))
    invoke('--recipe', recipe)
    assert model.read_bytes() == original
    print('unchanged receipt, dependency invalidation, opt-out and deterministic recook passed', flush=True)

    script = root/'Assets/view.js'
    script.write_text("""import {world} from 'judas';
export default class {
 constructor(){this.n=0;}
 update(){this.n++;}
 presentationUpdate(){
  const n=this.n;
  const z=n<7?4:n<17?9:n<23?24:n<28?9:4;
  world.setView({position:{x:n>=23&&n<28?100:0,y:0,z},rotation:{x:0,y:0,z:0,w:1}},60);
 }
}
""")
    Path(str(script)+'.judasmeta').write_text('JudasAssetMeta 1\nid "00000000000000000000000000000042"\ntype script\nsource ""\n')
    (root/'Scenes/main.judas').write_text(f'''JudasScene 3
settings
 name "Panels"
 world-origin 0 0 0
 sun-direction 0.4 0.7 0.35
 sun-color 1 1 1
 ambient 0.5 0.5 0.5
 background-color 0.05 0.05 0.05
 linear-rendering true
 exposure 1
 fidelity-policy none
 next-id 3
end
object 1 "View"
 position 0 0 0
 rotation 1 0 0 0
 scale 1 1 1
 scripts 1
 script.0.id 1
 script.0.asset "00000000000000000000000000000042"
 script.0.enabled true
 script.0.properties "{{}}"
end
object 2 "Panels"
 position 0 0 0
 rotation 1 0 0 0
 scale 1 1 1
 render mesh
 render.half-extents 1 1 1
 render.radius 1
 render.color 1 1 1
 render.alpha 1
 render.secondary-color 1 1 1
 render.secondary-alpha 1
 render.mesh-asset "{spec['assetId']}"
 render.texture-asset ""
 animation.enabled true
 animation.play-on-start true
 animation.loop true
 animation.clip "Rise"
 animation.speed 1
 animation.time 0
end
''')
    return project


def run(build, out):
    out.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy', XDG_DATA_HOME=str(out/'data'),
               XDG_CACHE_HOME=str(out/'cache'), XDG_CONFIG_HOME=str(out/'config'))

    def launch(tag, cmd, **options):
        log = out/(tag+'.log')
        with log.open('w') as f:
            subprocess.run(cmd, env=dict(env, **options), cwd=out, stdout=f, stderr=subprocess.STDOUT,
                           check=True, timeout=180)
        return log.read_text()

    project = prepare(build, out, env)
    launch('export', [build/'judas_export', '--native', project, out/'game'], JUDAS_ENGINE_ROOT=str(ROOT))
    project.parent.rename(out/'source-away')
    game = out/'relocated'
    (out/'game').rename(game)
    assert not list(game.rglob('*.gltf')) and not list(game.rglob('*.judasimport'))
    expected = {4: 16, 8: 8, 15: 8, 20: 4, 25: 0, 30: 16}
    for api in ('opengl', 'vulkan'):
        for h in (720, 1080):
            w = h*16//9
            tag = f'{api}-{h}'
            route = out/(tag+'.route')
            route.write_text(f'FRAMES 32\nFRAME_SECONDS 0.033333333\nPRESENT_ALL\nEXPECT_VIEWPORT {w} {h} 3\n'
                             + ''.join(f'SCREENSHOT {i} {out}/{tag}-{i}.png\n' for i in expected))
            log = launch(tag, [game/'judas'], JUDAS_GRAPHICS=api, JUDAS_WINDOW_SIZE=f'{w}x{h}',
                         JUDAS_TEST_SCRIPT=str(route))
            assert ('Vulkan backend:' if api == 'vulkan' else 'API=OpenGL') in log
            rows = [dict(re.findall(r'(\w+)=(\d+)', line))
                    for line in log.splitlines() if '[HarnessPresent]' in line]
            marks = {}
            for frame, triangles in expected.items():
                row = next(r for r in rows if int(r['frame']) == frame)
                assert int(row['cameraTriangles']) == triangles, (frame, row)
                assert int(row['cameraReduced']) == int(0 < triangles < 16), (frame, row)
                assert int(row['cameraVisible']) == int(triangles > 0), (frame, row)
                image = Image.open(out/f'{tag}-{frame}.png').convert('RGB')
                assert image.size == (w, h)
                r, g, b = np.asarray(image, dtype=int).transpose(2, 0, 1)
                red, green = (r > 2*g) & (r > 90), (g > 2*r) & (g > 90)
                if triangles:
                    assert red.sum() > 100 and green.sum() > 100
                    assert np.where(red)[1].mean() < np.where(green)[1].mean()
                    marks[frame] = [round(np.where(mask)[0].mean(), 1) for mask in (red, green)]
                else:
                    assert not red.any() and not green.any()
            assert all(abs(a-b) > 10 for a, b in zip(marks[8], marks[15])), marks
            print(tag, 'triangles', list(expected.values()), 'red/green y', marks, flush=True)


if __name__ == '__main__':
    run(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
