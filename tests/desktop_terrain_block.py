"""Run via agent-storage-guard run -- python3 -B tests/desktop_terrain_block.py build/native NEW_OUTPUT."""
from pathlib import Path
import json
import os
import re
import subprocess
import sys

from test_lake_editor import ROOT, prepare


def prepare_block(build, directory, layout):
    project, scene = prepare(directory, river=True)
    contents = scene.read_text()
    tile = re.search(r'^object 50 .*?^end\n', contents, re.M | re.S)[0]
    # The off-road fixture has deliberately different east and west rims.
    source = project.parent / 'Authoring/flat.judasterrain2'
    source.parent.mkdir(exist_ok=True)
    native = ROOT/'projects/terrain_v2_workshop'
    data = json.loads((native/'Authoring/highlands.judasterrain2').read_text())
    data.update(samplesX=65,samplesZ=65,spacing=1,heights=[0]*4225,weights=[[1,0,0,0]]*4225,
                layerTextures=['']*4,layerColours=[[.18,.5,.12]]*4)
    road = layout in ('strip','tee','cross')
    if road:
        # Identical opposite rims, real relief under the deck and both shoulders.
        data.update(heights=[.015*(min(x,64-x)+min(z,64-z)) for z in range(65) for x in range(65)])
        if layout == 'strip':
            data.update(spacing=.25)
    source.write_text(json.dumps(data))
    dest = project.parent/'Assets/Terrain'
    subprocess.run([build/'judas_terrain_author','v2-native',source,dest/'offroad.judasmodel'], check=True)
    for ext in ('judasmodel','preview.tga'):
        meta = (native/'Assets/terrain'/('highlands.'+ext+'.judasmeta')).read_text()
        (dest/('offroad.'+ext+'.judasmeta')).write_text(meta.replace('highlands.', 'flat.'))
    original = tile
    tile = tile.replace('render box','render mesh').replace('mesh-asset ""','mesh-asset "8a220000000000000000000000000002"').replace(
        'texture-asset ""','texture-asset "8a22000000000000000000000000000d"')
    coords = ([(x,z) for x in (-32,32) for z in (-32,32)] if layout != 'chain'
              else [(x,0) for x in range(-160,161,64)])
    if layout == 'strip':
        coords = [(x,0) for x in (-32,-16,0,16,32)]
        tile = tile.replace("32 8 32","8 8 8")
    scene.write_text(contents.replace(original, ''.join(
        tile.replace('object 50 ', f'object {50+i} ').replace('position 0 0.3 0', f'position {x} 0.3 {z}')
        for i,(x,z) in enumerate(coords))).replace('position 2 -0.9 10','position 2 2 10'))
    return project,scene,coords


def check(build, directory, api, size, layout, restart=False):
    directory.mkdir(parents=True)
    project,scene,coords = prepare_block(build,directory,layout)
    water = layout in ('pond','river','gridpond','release','wind','surf')
    road = layout in ('strip','tee','cross')
    if layout in ('gridpond','release','wind','surf'):
        scene.write_text(scene.read_text().replace('basic water, advanced OFF',{'release':'Headwater release','surf':'Surf coast','wind':'Wind pond'}.get(layout,'Advanced pond')))
        project.write_text(project.read_text().replace('advanced-fluid-dynamics "false"', 'advanced-fluid-dynamics "true"'))
    script = project.parent / 'Assets/scripts/player.js'
    js = script.read_text()
    script.write_text(js[:js.index('   const deck=')].replace('this.tick===60','this.tick===2') + '''
   const rays=[];
   for(const x of [-.01,0,.01]) for(const z of [-.01,0,.01]){
    const hit=physics.raycast({x,y:10,z},{x:0,y:-1,z:0},30,{ignored:[this.entity]});
    rays.push([Number(hit.entity.id),hit.point.y]);
   }
   console.log("CORNER "+JSON.stringify(rays));
''' + js[js.index('\n  }',js.index('   const deck=')):])
    if water:
        scene.write_text(scene.read_text().replace('position 2 2 10','position 2 -0.9 3'))
        body = script.read_text().replace('Drift under the protected span.', 'Check the four-tile corner.')
        body = body.replace('3.2 m/s river', '2 m/s river' if layout=='river' else 'Gravity release' if layout=='release' else 'coast' if layout=='surf' else 'pond')
        script.write_text(body.replace('rays.push', """const q=world.fluidSample({x,y:-1,z},up,.01,.02,right);
    console.log("WET "+JSON.stringify([q.immersion,q.velocity.z]));
    rays.push"""))
    if layout=='release':
        script.write_text(script.read_text().replace('if(this.tick===2){', '''if(this.tick===300){
    const q=world.fluidSample({x:0,y:-2.7,z:0},up,.01,.02,right);
    console.log("REACHED "+JSON.stringify([q.immersion,q.velocity.z]));
   }
   if(this.tick===2){'''))
    if road:
        script.write_text(script.read_text().replace('[-.01,0,.01]', '[-.1,0,.1]'))
    env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy', JUDAS_GRAPHICS=api)
    for key in ['CONFIG','STATE','CACHE','DATA']:
        env['XDG_'+key+'_HOME'] = str(directory / key)
    if size == '1920x1080':
        env['JUDAS_EDITOR_AUTOTEST_1080'] = '1'

    def launch(name, **options):
        log = directory / (name+'.log')
        with log.open('w') as f, log.with_suffix('.err').open('w') as err:
            subprocess.run([build/'judas_editor',project], env=dict(env, **options,
                           JUDAS_EDITOR_AUTOTEST=str(directory/name)), cwd=ROOT,
                           stdout=f,stderr=err, timeout=120, check=True)
        text = log.read_text() + log.with_suffix('.err').read_text()
        assert ('renderer=Vulkan' in text) == (api == 'vulkan'), log
        return text

    extra = {'JUDAS_EDITOR_AUTOTEST_RESTART': '1'} if restart else {}
    edit = launch('edit', JUDAS_EDITOR_AUTOTEST_COMMANDS='terrain-'+layout, **extra)
    assert '[drawable] '+size in edit and 'FAIL' not in edit and 'saved connected terrain: PASS' in edit, directory
    if layout=='wind':
        assert scene.read_text().count("fluid-volume.wind-response 1")==1
    assets = re.findall(r'terrain.asset "([^"]+)"',scene.read_text())
    expected = 3 if layout == 'strip' else 4 if layout != 'chain' else 2
    assert len(assets) == len(coords) and len(set(assets)-{'9ee34b6e47363c25384e6c54c60fdb58'}) == expected
    for suffix in ['0.play','0.resident','0.capture','1.quit']:
        (directory/('play.'+suffix)).touch()
    if layout in ('river','release'):
        (directory/'play.0.drive').touch()
    play = launch('play', JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1', JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1')
    assert 'finished 0' in play and 'diagnostics=0' in play, directory
    rays = json.loads(re.search(r'CORNER (\[.*\])',play)[1])
    if restart:
        samples = [json.loads(s) for s in re.findall(r'CORNER (\[.*\])', edit)]
        assert samples == [rays]*3, samples
        assert 'Stop retains unsaved revisions: PASS' in edit
        if water:
            wet_edit = [json.loads(q) for q in re.findall(r'WET (\[.*?\])',edit)]
            assert len(wet_edit)==27 and all(q[0]>.9 for q in wet_edit),wet_edit
    ids, heights = zip(*rays)
    if water:
        wet = [json.loads(q) for q in re.findall(r'WET (\[.*?\])',play)]
        if layout=='release':
            assert len(wet)==9 and all(q[0]==0 for q in wet),wet
            reached = json.loads(re.search(r'REACHED (\[.*?\])',play)[1])
            assert reached[0] > .5, reached
        else:
            assert len(wet)==9 and all(q[0]>.9 for q in wet),wet
        assert len(set(ids))==4 and max(heights)<-2 and max(heights)-min(heights)<.03,rays
        if layout=='river':
            drift = [json.loads(q) for q in re.findall(r'DRIFT (\[.*?\])',play)]
            assert all(q[1]<-1 for q in wet) and any(q[3]<0 and q[4]>.1 for q in drift),drift[-2:]
        folder = project.parent/'Authoring'
        def bed_heights(key):
            return json.loads((folder/f'lake-{key}.judasterrain2').read_text())['heights']
        a,b,c,d = map(bed_heights,assets)
        assert a[-65:]==b[:65] and c[-65:]==d[:65]
        assert a[64::65]==c[::65] and b[64::65]==d[::65]
        if layout=='surf':
            assert all(" surf1 " in (folder/'Lakes'/f'{k}.lake').read_text() for k in assets)
            print(api,size,"Four-tile coast with run-up",max(heights),flush=True)
            return
        moved = launch('move', JUDAS_EDITOR_AUTOTEST_COMMANDS='water-relocate')
        assert 'FAIL' not in moved and 'redo relocation: PASS' in moved, directory
        if layout=='wind':
            assert scene.read_text().count("fluid-volume.wind-response 1")==1
        after = re.findall(r'terrain.asset "([^"]+)"',scene.read_text())
        assert len(after)==4 and not set(after).intersection(assets)
        assert all(bed_heights(k)==[0]*4225 and not (folder/'Lakes'/f'{k}.lake').exists() for k in after[:3])
        minimum = min(bed_heights(after[3]))
        assert (minimum < -2.2 if layout=='release' else minimum == -2), minimum
        assert (folder/'Lakes'/f'{after[3]}.lake').exists()
    elif road:
        road_id = int(re.search(r'^object (\d+) "(?:T-junction|Crossroads|Two-lane road)"',scene.read_text(),re.M)[1])
        assert set(ids) == {road_id} and min(heights) > .31, rays
    else:
        assert len(set(ids)) == expected and min(heights) > .31 and max(heights)-min(heights)<.03, rays
    print(api,size,layout,sorted(set(ids)),min(heights),max(heights),flush=True)


if __name__ == '__main__':
    build, out = (Path(p).resolve() for p in sys.argv[1:3])
    for api in ('opengl','vulkan'):
        for size in ('1280x720','1920x1080'):
            layouts = {'--restart': ('block','cross','pond'), '--surf': ('surf',), '--wind': ('wind',), '--release': ('release',), '--advanced': ('gridpond',),
                       '--water': ('pond','river'), '--roads': ('strip','tee','cross')}
            for layout in next((v for k,v in layouts.items() if k in sys.argv), ('block','chain')):
                check(build,out/(api+size+layout),api,size,layout,restart='--restart' in sys.argv)
