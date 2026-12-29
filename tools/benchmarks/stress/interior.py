"""Author a deterministic, editable two-room depot and matched cost controls."""
from hashlib import sha256
import json
from pathlib import Path


SCRIPT = sha256(b'Judas depot benchmark controller v1').hexdigest()[:32]
STEEL = [.12, .19, .24]
OAK = [.57, .32, .16]
STOCK = ([.68, .31, .12], [.10, .47, .51], [.84, .63, .22], [.28, .39, .56])


def obj(number, name, position, **fields):
    return dict(id=number, name=name, fields=dict(position=position, rotation=[1, 0, 0, 0],
                                               scale=[1, 1, 1], **fields))


def box(number, name, position, half, color, motion=None):
    item = obj(number, name, position)
    fields = item['fields']
    fields.update({'render': {'symbol': 'box'}, 'render.half-extents': half,
                   'render.radius': .5, 'render.color': color, 'render.alpha': 1,
                   'render.secondary-color': [1, 1, 1], 'render.secondary-alpha': 1,
                   'render.mesh-asset': '', 'render.texture-asset': ''})
    if motion:
        fields.update({'body': {'motion': {'symbol': motion}, 'shape': {'symbol': 'box'}},
                       'body.half-extents': half, 'body.radius': .5, 'body.mass': 1,
                       'body.friction': .65, 'body.restitution': 0, 'body.initial-velocity': [0, 0, 0],
                       'body.managed': False, 'body.compound-count': 0})
    return item


def warehouse(objects, center, tier):
    def add(name, x, y, z, hx, hy, hz, color, solid=False):
        objects.append(box(1000 + len(objects), name, [center+x, y, z],
                           [hx, hy, hz], color, 'static' if solid else None))

    plaster = [.65, .69, .66]
    add('Solid roof', 0, 5.15, 0, 8.2, .15, 8.2, STEEL, True)
    add('Rear wall', 0, 2.5, -8, 8, 2.5, .12, plaster, True)
    for z, color in [(8, [.25, .45, .49]), (0, [.68, .48, .28])]:
        # No wall collider crosses either door opening.
        add('Lintel', 0, 4.25, z, 2, .75, .12, color, True)
        add('Door header', 0, 3.58, z, 2.1, .08, .19, STEEL)
        for side in [-1, 1]:
            add('Partition', side*5, 2.5, z, 3, 2.5, .12, color, True)
            add('Door frame', side*2.08, 1.75, z, .08, 1.75, .19, STEEL)
    for side in [-1, 1]:
        add('Side wall', side*7.9, 2.5, 0, .1, 2.5, 7.88, plaster, True)
        add('Aisle stripe', side*1.85, .003, 2, .04, .003, 9, STOCK[2])
        for z in [-4, 4]:
            add('Overhead track', side*2.6, 4.8, z, 1.8, .06, .08, STEEL)
            # Solid benches and shelving. The small containers are display props.
            add('Packing bench', side*4.25, .9, z-2.9, 1.45, .08, .46, OAK, True)
            for end in [-1, 1]:
                add('Bench support', side*4.25+end*1.3, .41, z-2.9, .07, .41, .4, STEEL)
                add('Shelf upright', side*6.9, 2.15, z+end*2.8, .71, 2.15, .06, STEEL, True)
            for row in range((2, 4, 6)[tier]):
                height = .1 + row * .72
                add('Shelf', side*6.9, height, z, .72, .055, 2.74, OAK, True)
                count = (3, 6, 12)[tier]
                for j in range(count):
                    h = .14 + .03*((3*j+row) % 5)
                    add('Shelf stock', side*6.8, height+.055+h, z+((j+.5)/count-.5)*5.4,
                        .43, h, 2.3/count, STOCK[(row+j) % 4])
    for z in (-7, -1, 1, 7):
        add('Roof truss', 0, 4.85, z, 7.8, .15, .1, STEEL)
    add('Dispatch desk', 0, .65, -7.1, 2.5, .65, .6, OAK, True)
    add('Dispatch counter', 0, 1.34, -7.1, 2.6, .04, .65, STEEL)


def depot(name, tier, tour, lamps, physics, shadows=True):
    settings = {'name': name, 'world-origin': [0, 0, 0], 'sun-enabled': False,
                'sun-direction': [-.4, .8, .5], 'sun-color': [1, .95, .85],
                'background-color': [.44, .63, .76], 'ambient': [.28, .31, .37],
                'fidelity-policy': {'mode': {'symbol': 'none'}}}
    props = {'tour': tour, 'lamps': lamps, 'cargo': 96 if physics else 0}
    objects = [
        obj(1, 'Depot route and machinery', [0, 0, 0], **{
            'scripts': 1, 'script.0.id': 1, 'script.0.asset': SCRIPT,
            'script.0.enabled': True, 'script.0.properties': json.dumps(props)}),
        obj(2, 'Gravity', [0, 0, 0], **{
            'gravity': {'kind': {'symbol': 'uniform'}, 'magnitude': 9.81},
            'gravity.region': {'shape': {'symbol': 'sphere'}, 'radius': 10000}}),
        box(3, 'Yard and floor slab', [0, -.2, 0], [48, .2, 30], [.31, .34, .38], 'static'),
    ]
    for i, (x, z) in enumerate([(-2.6, 3), (2.6, 3), (2.6, -3), (-2.6, -3)]):
        if lamps:
            item = obj(100+i, 'Work lamp', [x, 4.1, z])
            item['fields'].update({'rotation': [2**-.5, -2**-.5, 0, 0],
                                   'light': {'symbol': 'point' if i in (0, 3) else 'spot'},
                                   'light.color': [1, .72, .48] if x < 0 else [.56, .79, 1],
                                   'light.intensity': 38, 'light.range': 14, 'light.shadows': shadows,
                                   'light.cone': {'innerDegrees': 28, 'outerDegrees': 52}})
            objects.append(item)
    for i in range(96):
        side = -1 if i % 8 < 4 else 1
        x = side * (2.5 + .91*(i % 4))
        z = (-1 if i < 48 else 1) * (1.3 + .84*((i//8) % 6))
        objects.append(box(200+i, 'Consignment', [x, .28, z], [.29, .28, .29],
                           STOCK[(i+i//8) % 4], 'dynamic' if physics else 'static'))
    for building in range(-tier, tier+1):
        warehouse(objects, 18*building, tier)
    settings['next-id'] = max(o['id'] for o in objects) + 1
    return {'kind': 'scene', 'schema': 1, 'data': {'settings': settings, 'objects': objects}}


def prepare(out: Path, root: Path) -> dict[str, Path]:
    """Create fresh projects from the stock desktop project settings and a shared controller."""
    out = out.resolve()
    out.mkdir(parents=True)
    template = json.loads((root/'projects/physics_stress_lab/physics_stress_lab.judasproj').read_text())
    data = template['data']
    data.update(startupScene='Scenes/depot.judas', runtimeAssets=[], exportScenes=[],
                input=[{'name': 'move_rig', 'axis': False,
                        'bindings': [{'control': 'key:M', 'scale': 1, 'deadzone': 0}]}])
    cases = {'hall-light': (0, True, True, False), 'hall-typical': (1, True, True, False),
             'hall-heavy': (2, True, True, False)}
    for key in ('none', 'lights', 'physics', 'both'):
        cases['shell-'+key] = (1, False, key in ('lights', 'both'), key in ('physics', 'both'))
    cases['shell-direct'] = (1, False, True, False, False)
    projects = {}
    for key, params in cases.items():
        folder = out/key
        (folder/'Assets').mkdir(parents=True)
        (folder/'Scenes').mkdir()
        (folder/'Assets/hall.js').write_bytes(Path(__file__).with_name('hall.js').read_bytes())
        (folder/'Assets/hall.js.judasmeta').write_text(
            f'JudasAssetMeta 1\nid "{SCRIPT}"\ntype script\nsource "Depot stress suite"\n')
        data.update(name='Depot '+key, saveIdentity=sha256(('depot/'+key).encode()).hexdigest())
        project = folder/'Depot.judasproj'
        project.write_text(json.dumps(template, indent=2)+'\n')
        (folder/'Scenes/depot.judas').write_text(json.dumps(depot(key, *params), separators=(',', ':'))+'\n')
        projects[key] = project
    return projects
