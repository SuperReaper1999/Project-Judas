"""Market square on the frozen combined workshop, with its original camera and receipts."""
import json
from pathlib import Path
import shutil

SCRIPT_ID = "95fadc3c9bfa40208418eb00352756e4"
TIMBER = [.31, .15, .066]
PLASTER = [.83, .70, .51]


def _market(scene, heavy, moving_layer):
    data = scene['data']
    data['settings']['next-id'] = 9000
    objects = data['objects']
    assert not any(o['id'] >= 2800 for o in objects)

    # Required GPU particle collision accepts stationary snapshots only. Keep
    # the terrain, pens and shops on Default (bit 0). The movers keep their
    # all-layer gameplay masks, so contact and the aisle queries are unchanged.
    for item in objects:
        fields = item['fields']
        if fields.get('motor.enabled'):
            fields['motor.collisionLayer'] = moving_layer
        if item['id'] == 2100:
            fields['particle.collision-layers'] = 1

    def add(identity, name, position, fields, rotation=(1, 0, 0, 0)):
        fields.update(position=position, rotation=rotation, scale=[1, 1, 1])
        objects.append(dict(id=identity, name=name, fields=fields))

    def solid(identity, name, position, half, colour, rolling=False):
        shape = 'sphere' if rolling else 'box'
        add(identity, name, position, {
            'render': {'symbol': shape}, 'render.half-extents': half, 'render.radius': half[0],
            'render.color': colour, 'render.alpha': 1, 'render.secondary-color': [.7]*3,
            'render.secondary-alpha': 1, 'render.mesh-asset': '', 'render.texture-asset': '',
            'body': {'motion': {'symbol': 'dynamic' if rolling else 'static'}, 'shape': {'symbol': shape}},
            'body.collision-layer': moving_layer if rolling else 0,
            'body.half-extents': half, 'body.radius': half[0], 'body.mass': 1,
            'body.friction': .4, 'body.restitution': .08, 'body.initial-velocity': [0]*3,
            'body.managed': False, 'body.compound-count': 0
        })

    count = 64 if heavy else 16
    add(2800, 'Market traffic', [0, 0, 0], {
        'scripts': 1, 'script.0.id': 1, 'script.0.asset': SCRIPT_ID,
        'script.0.enabled': True, 'script.0.properties': json.dumps({'cargo': count})
    })
    for i, side in enumerate((-1, 1)):
        solid(3000+i, 'Aisle end rail', [side*5.75, 3.4, 6.1], [.075, .4, 2.62], TIMBER)
    for pen, z in enumerate((2.72, 9.86)):
        for i, side in enumerate((-1, 1)):
            solid(3010+4*pen+i, 'Bin side', [0, 3.25, z+side*.58], [5.3, .25, .05], TIMBER)
            solid(3012+4*pen+i, 'Bin end', [side*5.35, 3.25, z], [.05, .25, .63], TIMBER)
        cols = 16 if heavy else 8
        for i in range(count//2):
            x = .59 * (i%cols-(cols-1)/2)
            dz = (-.24 if i < cols else .24) if heavy else 0
            solid(4000+pen*count//2+i, 'Rolling parcel', [x, 3.23, z+dz], [.17]*3,
                  [.96, .34 if i%2 else .68, .09], True)

    # The two street-facing doors open beyond the rails. Extra storefronts
    # share the boardwalk and have their own front entrances. All shelves,
    # counters, doorways, windows and roofs use the visible collision shape.
    for shop in range(4 if heavy else 2):
        side = 1 if shop%2 else -1
        x = side*(8.8+5.8*(shop//2))
        trim = [.07, .39, .46] if side>0 else [.76, .22, .13]
        parts = [
            ('Foundation', 0, 1.5, 0, 2.8, 1.5, 2.3, TIMBER),
            ('Back wall', 0, 4.55, -2.2, 2.8, 1.55, .1, PLASTER),
            ('Outer wall', 2.7, 4.55, 0, .1, 1.55, 2.1, PLASTER),
            ('Side wall', -2.7, 4.55, -.85, .1, 1.55, 1.25, PLASTER),
            ('Side lintel', -2.7, 5.75, 1.25, .1, .35, .85, trim),
            ('Shop front', 1, 3.5, 2.2, 1.8, .5, .1, PLASTER),
            ('Sign', 0, 5.75, 2.2, 2.8, .35, .1, trim),
            ('Window post', -.7, 4.7, 2.2, .1, .7, .1, TIMBER),
            ('Window post', 2.7, 4.7, 2.2, .1, .7, .1, TIMBER),
            ('Roof', 0, 6.2, 0, 2.87, .1, 2.6, trim),
            ('Counter', .8, 3.5, .35, 1.5, .5, .32, TIMBER),
        ]
        for level in range(3):
            parts.append(('Shelf', .3, 3.7+.7*level, -1.86, 2.19, .06, .24, TIMBER))
        for i, (name, dx, y, dz, w, h, d, colour) in enumerate(parts):
            solid(5000+shop*100+i, name, [x+side*dx, y, 8.5+dz], [w, h, d], colour)

    for i in range(12 if heavy else 4):
        point = i%4 in (0, 3)
        row, col = divmod(i, 4)
        add(6000+i, 'Market lantern', [(-1 if col%2 else 1)*(3.5+row*3), 6.65,
                                      (4.2 if col<2 else 9.3)+row*.28], {
            'light': {'symbol': 'point' if point else 'spot'},
            'light.color': [1, .77, .49] if point else [.60, .82, 1],
            'light.intensity': 30, 'light.range': 10,
            'light.cone': {'innerDegrees': 29, 'outerDegrees': 49},
            'light.shadows': True, 'light.shadow-priority': 10-row
        }, [.7071067811865476, -.7071067811865476, 0, 0])


def prepare(out: Path, root: Path, frozen: Path) -> dict[str, Path]:
    """Derive both variants without writing through to any of the frozen inputs."""
    out = out.resolve()
    out.mkdir(parents=True)
    project = json.loads((frozen/'terrain_v2_workshop.judasproj').read_text())
    collision = project['data']['classification']['collision']
    moving_layer = collision['nextId']
    collision['entries'].append({'id': moving_layer, 'name': 'Market movers'})
    collision['nextId'] += 1
    result = {}
    for key in ('all-typical', 'all-heavy'):
        folder = out/key
        (folder/'Scenes').mkdir(parents=True)
        # Keep the CC0 performer source and import recipe with its cooked model.
        for directory in ('Assets', 'Authoring', 'Sources', 'Imports'):
            shutil.copytree(frozen/directory, folder/directory)
        scripts = folder/'Assets/scripts'
        shutil.copyfile(Path(__file__).with_name('market.js'), scripts/'market.js')
        (scripts/'market.js.judasmeta').write_text(f'JudasAssetMeta 1\nid "{SCRIPT_ID}"\ntype script\nsource ""\n')
        scene = json.loads((frozen/'Scenes/combined.judas').read_text())
        _market(scene, key == 'all-heavy', moving_layer)
        (folder/'Scenes/combined.judas').write_text(json.dumps(scene, separators=(',', ':')))
        project['data']['name'] = 'Market square '+key
        result[key] = folder/(key+'.judasproj')
        result[key].write_text(json.dumps(project, indent=2))
    return result
