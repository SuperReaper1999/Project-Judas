"""Exercise the public return query on temporary stock lab variants, without
changing the stock controller consumed by external SDK experiments."""
import json
import math
import os
from pathlib import Path
import subprocess
import sys

here = Path(__file__).resolve().parent
build, out = map(lambda arg: Path(arg).resolve(), sys.argv[1:3])
out.mkdir(parents=True)
env = dict(os.environ, SDL_AUDIODRIVER='dummy', XDG_CONFIG_HOME=str(out/'config'),
           XDG_CACHE_HOME=str(out/'cache'), XDG_DATA_HOME=str(out/'data'))

def run(log, command, cwd=None, **extra):
    with log.open('w') as stream, log.with_suffix('.stderr').open('w') as diagnostics:
        subprocess.run(command, env=dict(env, **extra), cwd=cwd, timeout=180,
                       stdout=stream, stderr=diagnostics, check=True)

def prepare(case):
    project = out/case/'lab'
    subprocess.run([sys.executable, '-B', here/'generate.py', project, case], check=True)
    source = project/'Assets/scripts/lab.js'
    code = source.read_text()
    start = code.index('  // Probe the remaining upright headroom')
    end = code.index('  if(this.aborted)', start)
    # The blocked variant must be rejected by the actual capsule, with no
    # hand-built sphere cast or assumptions about the mapped limb names.
    code = code[:start]+"""  if(k===75){
   const status=r.recoveryStatus({position:[root.x,0,root.z],rotation:[0,0,0,1]});
   console.log('clearance '+status);
   this.blocked=status!=='ready';
  }
"""+code[end:]
    start = code.index("   r.setMode('animation',{resumeMotor:true")
    end = code.index('   this.done=k;', start)
    source.write_text(code[:start]+"""   const placement={position:[root.x,root.y-.98,root.z],rotation:[0,0,0,1]};
   const status=r.recoveryStatus(placement);
   console.log('returnCheck '+status);
   if(status!=='ready'){
    r.setMode('passive',{motorHandoff:true});
    this.aborted=k;
    return;
   }
   r.setMode('animation',{resumeMotor:true,maxRecoveryDistance:1.1,fade:.32,placement});
"""+code[end:])
    run(project.parent/'import.log', [build/'judas_model_import_cli','--recipe',
                                      project/'Imports/performer.judasimport'])
    return project/'lab.judasproj'

def verify(log, case):
    lines = log.read_text().splitlines()
    def rows(key):
        prefix = 'JS: '+key+' '
        return [json.loads(line[len(prefix):]) for line in lines if line.startswith(prefix)]
    blocked = case == 'blocked'
    assert rows('supine') == [case == 'supine'], log
    assert 'JS: clearance '+('blocked' if blocked else 'ready') in lines, log
    motor = rows('motor')
    pivot = rows('pivot')
    assert len(pivot)>=451 and all(row[0]==i+1 for i,row in enumerate(pivot)), log
    assert max(math.dist(a[1:],b[1:]) for a,b in zip(pivot,pivot[1:])) < .06, log
    if blocked:
        state, = rows('afterRelease')
        assert rows('release') == [75] and not motor and state['mode']=='passive', log
        assert state['drives'] and all(d['torque']==0 for d in state['drives']), log
        assert max(row[2] for row in pivot[-60:])<.2, log
        print(case, log.parent.name, log.name, 'passive', flush=True)
        return
    assert lines.count('JS: returnCheck ready') == 1 and not rows('release'), log
    rise = rows('rise')
    assert len(rise)>=24 and all(min(r[7:9])>0 and r[4]>.985 for r in rise[-24:]), log
    assert len(motor)>=60 and all(m[4] for m in motor[2:]), log
    distance = motor[22][3]-motor[-1][3]
    assert distance>.6, log
    print(case, log.parent.name, log.name, 'walk_m', round(distance,4), flush=True)

for case in ('normal','supine','blocked'):
    project = prepare(case)
    base = project.parent.parent
    run(base/'export.log',[build/'judas_export',project,base/'package'])
    game = base/'relocated game'
    (base/'package').rename(game)
    for api in ('opengl','vulkan'):
        for size in ('1280x720','1920x1080'):
            work = base/(api+size)
            work.mkdir()
            prefix = work/'play'
            for suffix in ('0.resident','0.drive','0.play','1.quit'):
                Path(f'{prefix}.{suffix}').touch()
            edit = dict(JUDAS_GRAPHICS=api,JUDAS_EDITOR_AUTOTEST=str(prefix),
                        JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1')
            if size == '1920x1080':
                edit['JUDAS_EDITOR_AUTOTEST_1080']='1'
            log = work/'editor.log'
            run(log,[build/'judas_editor',project],**edit)
            assert all(s in log.with_suffix('.stderr').read_text() for s in
                       ('diagnostics=0','finished 0','toolbar Stop activated: PASS')), log
            verify(log,case)
            route = work/'route'
            route.write_text(f'FRAMES 452\nFRAME_SECONDS 0.016666667\nSCREENSHOT 380 {work}/scene.png\n')
            run(work/'log',[game/'judas',game/'game.judasproj'],cwd=work,
                JUDAS_ENGINE_ROOT=str(game/'engine'), JUDAS_GRAPHICS=api,
                JUDAS_WINDOW_SIZE=size,JUDAS_TEST_SCRIPT=str(route))
            verify(work/'log',case)
