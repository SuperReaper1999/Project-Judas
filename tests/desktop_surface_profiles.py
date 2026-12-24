"""Guarded Browser Player Lab walk across two named surfaces and an inline legacy floor."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def prepare(out):
    project = out/'lab'
    shutil.copytree(ROOT/'projects/browser_player_lab', project)
    scene = project/'Scenes/main.judas'
    text = scene.read_text().replace('next-id 14', 'next-id 16')
    floor = re.search(r'^object 2 .*?^end\n', text, re.M | re.S)[0]

    def slab(n, z, half):
        return (floor.replace('object 2 ', f'object {n} ').replace('position 0 -0.5 0', f'position 0 -0.5 {z}')
                .replace('half-extents 12 0.5 12', f'half-extents 12 0.5 {half}')
                .replace('friction 0.6', 'friction 0.83').replace('restitution 0.1', 'restitution 0.04'))

    scene.write_text(text.replace(floor, slab(2, 8.5, 3.5)+slab(14, 4, 1)+slab(15, -4.5, 7.5)))
    # Drive the normal motor. Never set a pose or fake a supported state.
    motor = project/'Assets/motor.js'
    motor.write_text(motor.read_text().replace("input.axis('move_y')", "(pose.position.z>1?1:0)"))
    script = project/'Assets/player.js'
    script.write_text(script.read_text().replace('import {input,', 'import {physics,input,').replace(
        'this.state.time+=dt;', '''this.state.time+=dt;
  if(!this.entity.character.state.supported)return;
  const origin=this.entity.transform.position, direction={x:0,y:-1,z:0};
  const filter={ignored:[this.entity]};
  const hit=physics.raycast(origin,direction,3,filter);
  if(hit && this.lastFloor!==hit.entityId){
    const batch=physics.raycastMany([{origin,direction,maximum:3}],filter)[0];
    this.lastFloor=hit.entityId;
    console.log("SURFACE_PROBE "+JSON.stringify([hit.entityId,origin.z,hit.surface,hit.physicalMaterial,
      batch.surface,hit.entity.physicalMaterial,hit.surface===null]));
  }'''))
    return project/'Browser_Player_Lab.judasproj', scene


def main(build, out, effects=None):
    out.mkdir()
    project, scene = prepare(out)
    if effects: effects.prepare(out, project, scene)
    env = {k: v for k, v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(JUDAS_ENGINE_ROOT=str(ROOT), SDL_AUDIODRIVER='dummy', XDG_DATA_HOME=str(out/'data'),
               XDG_CONFIG_HOME=str(out/'config'), XDG_CACHE_HOME=str(out/'cache'))

    def run(name, cmd, **options):
        log = out/(name+'.log')
        with log.open('w') as stream, log.with_suffix('.stderr').open('w') as diagnostics:
            subprocess.run(cmd, stdout=stream, stderr=diagnostics, check=True, timeout=240,
                           env=dict(env, **options))
        return log.read_text()+'\n'+log.with_suffix('.stderr').read_text()

    def editor(name):
        return run(name, [build/'judas_editor', project], JUDAS_EDITOR_AUTOTEST=str(out/name),
                   JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1')

    if effects and hasattr(effects, 'author_landscape'):
        effects.author_landscape(build, out, project, scene, run)
    (out/'author.0.surfaces').touch()
    assert '[surface] assign and history PASS' in editor('author')
    shutil.copyfile(out/'author.0.saved.judas', scene)
    if effects: effects.configure(scene)
    ids = re.findall(r'body.physical-material "([^"]+)"', scene.read_text())
    assert len(set(ids)) == len(ids) == 2

    def check(log):
        if effects and hasattr(effects, 'check_landscape'):
            effects.check_landscape(log)
            return
        rows = [json.loads(line) for line in re.findall(r'SURFACE_PROBE (\[.*?\])', log)]
        assert [r[0] for r in rows] == ['2', '14', '15'], rows
        assert rows[0][1] > 5 and 3 <= rows[1][1] <= 5 and rows[2][1] <= 3, rows
        for row, surface, key in zip(rows, ['wood', 'gravel', None], ids+[None]):
            _, _, single, asset, batch, factors, fallback = row
            assert single == batch == surface and asset == factors['asset'] == key, row
            assert fallback == (surface is None), row
            assert abs(factors['friction']-.83) < 1e-5 and abs(factors['restitution']-.04) < 1e-5, row
        print([(row[0], row[2]) for row in rows], flush=True)
        if effects: effects.check(log)

    for suffix in ['0.play', '0.drive', '0.resident', '1.quit']:
        (out/('play.'+suffix)).touch()
    play = editor('play')
    assert 'finished 0' in play and 'diagnostics=0' in play
    check(play)
    if effects and hasattr(effects, 'compare_disabled'):
        effects.compare_disabled(scene, out, editor, play)
    run('export', [build/'judas_export', '--native', project, out/'game'])
    moved = out/'relocated'
    (out/'game').rename(moved)
    project.parent.rename(out/'source-away')
    assert len(list(moved.rglob('*.judasphysmat'))) == 2
    for api in ('opengl', 'vulkan'):
        for size in (720, 1080):
            name = f'{api}-{size}'
            width = size*16//9
            route = out/(name+'.route')
            route.write_text(f'FRAMES {210 if effects else 120}\nFRAME_SECONDS 0.016666667\nEXPECT_VIEWPORT {width} {size} 30\n'
                             f'SCREENSHOT 45 {out}/{name}.png\n')
            log = run(name, [moved/'judas'], JUDAS_TEST_SCRIPT=str(route), JUDAS_GRAPHICS=api,
                      JUDAS_WINDOW_SIZE=f'{width}x{size}')
            assert ('Vulkan backend:' if api == 'vulkan' else 'API=OpenGL') in log
            assert (out/(name+'.png')).is_file()
            print(name, end=' ')
            check(log)


if __name__ == '__main__':
    main(*(Path(arg).resolve() for arg in sys.argv[1:]))
