"""Rotated Terrain V2 Inspector -> published paint -> motor rays and four rolling wheels."""
import json
from pathlib import Path
import re
import shutil
import sys

import desktop_surface_profiles as profiles
import desktop_tyre_effects as tyres


def prepare(out, project, scene):
    tyres.prepare(out, project, scene)


def author_landscape(build, out, project, scene, run):
    # The Inspector test sculpts around local zero, well away from the driving lane.
    template = out/'template'
    shutil.copytree(profiles.ROOT/'projects/terrain_v2_workshop', template)
    path = template/'Authoring/highlands.judasterrain2'
    source = json.loads(path.read_text())
    source['heights'] = [0]*len(source['heights'])
    source['layerTextures'] = ['']*4
    source['layerColours'] = [[.6,.25,.08], [.45,.45,.45], [.1,.6,.12], [1,1,1]]
    source['layerSurfaces'] = ['', 'gravel', '', 'unused']
    # World z = -5 - local x. Deliberately leave the third band unmapped.
    for i in range(len(source['weights'])):
        z = -5 - (i % 97 - 48)*.5
        source['weights'][i] = ([1,0,0,0] if z > 5 else [.5,.5,0,0] if z == 5
                                else [0,1,0,0] if z >= 3 else [0,0,1,0])
    path.write_text(json.dumps(source))
    run('cook', [build/'judas_terrain_author', 'v2-native', path, template/'Assets/terrain/highlands.judasmodel'])
    authored = out/'workshop'
    run('inspector', [build/'judas_terrain_v2_editor_tests', authored, template, '--inspector'])
    assert json.loads((authored/'Authoring'/path.name).read_text())['layerSurfaces'][0] == 'wood'
    for suffix in ('judasterrain', 'judasterrain.judasmeta', 'judasmodel', 'judasmodel.judasmeta',
                   'preview.tga', 'preview.tga.judasmeta'):
        asset = authored/('Assets/terrain/highlands.'+suffix)
        shutil.copyfile(asset, project.parent/'Assets'/asset.name)
    text = scene.read_text()
    for key in (2, 14):
        deck = re.search(rf'^object {key} .*?^end\n', text, re.M | re.S)[0]
        raised = deck.replace('half-extents 12 0.5', 'half-extents 1 0.5')
        # Put the wood deck over gravel and move the gravel deck out of its way.
        text = text.replace(deck, re.sub(r'position 0 -0.5 .*', 'position 9 0 4' if key == 2
                                        else 'position -10 0 -10', raised))
    owner = (authored/'Scenes/highlands.judas').read_text().split('object 1 "', 1)[1].split(' nav.surface.', 1)[0]
    owner = owner.replace('position 0 0 0','position 0 0 -5').replace('rotation 1 0 0 0','rotation 0.70710678 0 0.70710678 0')
    scene.write_text(re.sub(r'^object 15 .*?^end\n', 'object 15 "'+owner+'end\n', text, flags=re.M|re.S))
    player = project.parent/'Assets/player.js'
    player.write_text(player.read_text().replace('this.lastFloor!==hit.entityId','this.lastFloor!==hit.surface')
        .replace('this.lastFloor=hit.entityId;', '''this.lastFloor=hit.surface;
    const deck=physics.raycast({x:9,y:2,z:4},direction,3,filter);
    const tie=physics.raycast({x:0,y:2,z:5},direction,3,filter);
    const seam=physics.raycast({x:0,y:2,z:3},direction,3,filter);
    console.log("DECK "+JSON.stringify([deck.entityId,deck.surface,tie.surface,seam.surface]));'''))


def configure(scene):
    tyres.configure(scene)


def check_landscape(log):
    hits = [json.loads(line) for line in re.findall(r'SURFACE_PROBE (\[.*?\])', log)]
    assert [(h[0],h[2],h[3],h[4]) for h in hits] == [
        ('15', name, None, name) for name in ('wood','gravel',None)], hits
    assert 'DECK ["2","wood","wood","gravel"]' in log
    rows = [json.loads(line.split('TYRE_FRAME ')[1]) for line in log.splitlines() if 'TYRE_FRAME [' in line]
    loaded = [r for r in rows if r[1] and r[7]>0]
    assert any(r[3]=='gravel' and r[14]=='wood' for r in loaded)
    assert {r[3] for r in loaded} == {'wood','gravel',None}
    for r in loaded:
        z = r[5]['z']
        if min(abs(z - 5), abs(z - 2.75)) > 1e-4:
            assert r[3] == ('wood' if z > 5 else 'gravel' if z > 2.75 else None), r
    assert all(r[2]=='15' and r[4] is None for r in loaded)
    print('motor and mixed wheels', len(loaded), 'loaded samples', flush=True)


if __name__ == '__main__':
    profiles.main(*(Path(arg).resolve() for arg in sys.argv[1:]), effects=sys.modules[__name__])
