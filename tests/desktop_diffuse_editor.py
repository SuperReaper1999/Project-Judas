"""Ordinary editor bake, invalid edit, save, reopen and rebake across a doorway."""
import os
from pathlib import Path
import shutil
import subprocess
import sys

from desktop_diffuse_probe import ROOT, fixture, measure


def rooms(build, out):
    project, scene, wall = fixture(build, out)
    # Start with the unbaked authored scene. The hidden box is a layout guide
    # only. A partition, doorway and lintel divide two open-front rooms.
    data = scene.read_text().replace('Browser Player Lab', 'Two room bounce fixture').replace(
        'next-id 20', 'next-id 23')
    assert 'diffuse-' not in data
    for obj, name, pos, size in (
            (19,'Left room guide','-1.9 2 -.5','1.9 1.95 1.5'),
            (20,'Partition rear','0 2 -.5','.07 2 .5'),
            (21,'Partition front','0 2 2.5','.07 2 .5'),
            (22,'Door lintel','0 3.5 1','.07 .5 1')):
        data += f'''object {obj} "{name}"
 position {pos}
 rotation 1 0 0 0
 scale 1 1 1
 render box
 render.visible {"false" if obj==19 else "true"}
 render.half-extents {size}
 render.radius .5
 render.color 1 1 1
 render.materials "1 \\"00000000000000000000000000061000\\" 0"
 render.alpha 1
 render.secondary-color 1 1 1
 render.secondary-alpha 1
 render.mesh-asset ""
 render.texture-asset ""
end
'''
    scene.write_text(data)
    return project,scene,wall


def run(build, out, actions_only):
    out.mkdir()
    project,scene,wall = rooms(build,out)
    env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy')

    def launch(name, cmd, **opts):
        path = out/(name+'.log')
        # A unique data/config/cache home per launch also keeps editor layouts
        # and generated games from inheriting the last run's saved state.
        home = out/'homes'/name
        opts.update(XDG_DATA_HOME=str(home/'data'), XDG_CONFIG_HOME=str(home/'config'),
                    XDG_CACHE_HOME=str(home/'cache'))
        with path.open('w') as log:
            subprocess.run(cmd,env=dict(env,**opts),stdout=log,stderr=subprocess.STDOUT,
                           timeout=240,check=True)
        text = path.read_text()
        if 'JUDAS_GRAPHICS' in opts:
            if opts['JUDAS_GRAPHICS']=='vulkan':
                assert 'Vulkan backend:' in text
            else:
                assert 'API=OpenGL' in text and 'Vulkan backend:' not in text
        return text

    def editor(name, api='opengl', h=1080):
        return launch(name,[build/'judas_editor',project],JUDAS_ENGINE_ROOT=str(ROOT),
                      JUDAS_EDITOR_AUTOTEST=str(out/name), JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',
                      JUDAS_GRAPHICS=api,JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1',
                      **({'JUDAS_EDITOR_AUTOTEST_1080':'1'} if h==1080 else {}))

    def action(name, mode, expected, api='opengl'):
        (out/(name+'.0.diffuse')).write_text(mode)
        before = scene.read_bytes()
        text = editor(name,api)
        assert expected+': PASS' in text and ': FAIL' not in text
        assert scene.read_bytes()==before  # no implicit overwrite
        saved = out/(name+'.0.saved.judas')
        if mode in ('author','rebake','remove'):
            assert saved.is_file()
            shutil.copyfile(saved,scene)
        print(name, expected, 'PASS',flush=True)

    shutil.copyfile(scene,out/'default.scene')
    action('author','author','Bounce save and reload')
    action('reopen-red','reopen','Reopened bake is current','vulkan')
    action('unsupported','invalid','Non-box selection refused without edits')
    red = scene.read_text()
    assert 'diffuse-setup-v1' in red and 'diffuse-probe-v1' in red
    # Check editor and CLI use the same algorithm and persisted key.
    cli = out/'cli.judas'
    subprocess.run([build/'judas_diffuse_bake',scene,wall.parent,cli,
                    *'-1.9 2 -.5 1.9 1.95 1.5 .5 18 14 15 16 17 20 21 22'.split()],check=True)
    assert cli.read_text()==red
    line = next(x for x in red.splitlines() if 'diffuse-setup-v1' in x)
    fields = line.split()
    fields[4] = '-1'
    for change,replacement in (
            ('bad-hash',line.split('"')[0]+'"xyz" 14'), ('duplicate',line+' 14'),
            ('too-many',line+' 99'*32), ('bad-bounds',' '.join(fields)),
            ('overflow-id',line+' 18446744073709551617')):
        invalid = out/(change+'.judas')
        invalid.write_text(red.replace(line,replacement))
        target = out/'unexpected.judas'
        result = subprocess.run([build/'judas_diffuse_bake',invalid,wall.parent,target,
                                 *'-1.9 2 -.5 1.9 1.95 1.5 .5 18 15'.split()],capture_output=True)
        assert result.returncode==1 and not target.exists() and b'diffuse' in result.stderr
        print(change,result.stderr.decode().strip(),flush=True)
    shutil.copyfile(out/'blue.judasmat',wall)
    action('changed','rebake','Bounce save and reload','vulkan')
    action('reopen-blue','reopen','Reopened bake is current')
    action('disabled','remove','Bounce save and reload')
    assert 'diffuse-probe-v1' not in scene.read_text() and 'diffuse-setup-v1' in scene.read_text()
    if actions_only:
        return

    matrix = [(a,h,f'{a}-{h}') for a in ('opengl','vulkan') for h in (720,1080)]
    samples = {}
    for mode,source in [('default','default.scene'),('red','author.0.saved.judas'),
                        ('blue','changed.0.saved.judas'),('off','disabled.0.saved.judas')]:
        shutil.copyfile(out/source,scene)
        shutil.copyfile(out/('red.judasmat' if mode in ('default','red') else 'blue.judasmat'),wall)
        for api,h,tag in matrix:
            name = f'editor-{mode}-{tag}'
            for mark in ('0.capture','0.resident','0.play','1.quit'):
                (out/f'{name}.{mark}').touch()
            log = editor(name,api,h)
            assert 'finished 0' in log and 'failed=0' in log and 'diagnostics=0' in log
            samples[name] = measure(out/f'{name}.0.png',h,True)
            print(name,samples[name],flush=True)
        launch('export-'+mode,[build/'judas_export','--native',project,out/'game'],JUDAS_ENGINE_ROOT=str(ROOT))
        project.parent.rename(out/'source-away')
        target = out/('relocated-'+mode)
        (out/'game').rename(target)
        for api,h,tag in matrix:
            name = f'player-{mode}-{tag}'
            route = out/(name+'.route')
            route.write_text(f'FRAMES 40\nFRAME_SECONDS 0.016666667\nEXPECT_VIEWPORT {h*16//9} {h} 30\n'
                             f'SCREENSHOT 35 {out}/{name}.png\n')
            assert not project.parent.exists()
            launch(name,[target/'judas'],JUDAS_GRAPHICS=api,JUDAS_TEST_SCRIPT=str(route),
                   JUDAS_WINDOW_SIZE=f'{h*16//9}x{h}')
            samples[name] = measure(out/f'{name}.png',h,False)
            print(name,samples[name],flush=True)
        (out/'source-away').rename(project.parent)
    for host in ('editor','player'):
        for _,_,tag in matrix:
            base, red, blue, off = [samples[f'{host}-{m}-{tag}'] for m in ('default','red','blue','off')]
            assert base==off
            assert red[0][0]>blue[0][0]+15 and blue[0][2]>red[0][2]+15
            for row,channel in ((red,0),(blue,2)):
                assert row[0][channel]>row[1][channel]+4 and row[1][channel]>base[1][channel]+4
                assert row[2]==base[2]
    print('PASS two rooms / editor Play and cold relocated players',flush=True)


if __name__=='__main__':
    run(Path(sys.argv[1]).resolve(),Path(sys.argv[2]).resolve(),'--actions-only' in sys.argv)
