"""Real backward fall: guarded return with full effort, passive refusal with a weak arm.

This is a stock-rig demonstration, not a general get-up controller. Run from
any directory with the build directory and a fresh output directory.
"""
import argparse
import json
import math
import os
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def replace_once(text, before, after):
    if text.count(before) != 1:
        raise RuntimeError('Recovery Lab fixture no longer matches: '+before[:80])
    return text.replace(before, after, 1)


def prepare(build, root):
    project = root/'lab'
    subprocess.run([sys.executable, '-B', HERE/'generate.py', project, 'fall'], check=True)
    script = project/'Assets/scripts/lab.js'
    code = script.read_text()
    code = replace_once(code, 'this.live ? 1 : input.held',
                        "this.live ? (input.held('jump') ? .08 : 1) : input.held")
    code = replace_once(code,
        'constructor({entity}){this.actor=entity;this.tick=0;this.stable=0;this.state={};}',
        'constructor({entity}){this.actor=entity;this.state={tick:0,stable:0};}\n'
        ' restore(){console.log("P5_RESTORED "+JSON.stringify({tick:this.state.tick,live:this.state.live,chosen:this.state.chosen}));}')
    # Runtime handles stay in the constructor; every controller decision that
    # survives a save belongs to the explicitly persisted script state.
    fields = ('aborted balancing blocked chest chosen done failed falling gather '
              'impulse kick live regions rest stable supine tick transferred unbalanced missingBrace').split()
    for field in fields:
        code = re.sub(r'\bthis\.'+field+r'\b', 'this.state.'+field, code)
    start = code.index('  // Probe the remaining upright headroom')
    end = code.index('  if(this.state.aborted)', start)
    code = code[:start]+'''  if(k===75){
   const status=r.recoveryStatus({position:[root.x,0,root.z],rotation:[0,0,0,1]});
   console.log('clearance '+status);this.state.blocked=status!=='ready';
  }
'''+code[end:]
    before = '  if(this.state.blocked || l===null'
    after = '''  // This particular supine clip expects two loaded palms in its brace
  // window. Contacts are solved impulses, not animation pose. Refuse if a
  // palm has no measurable load for eight consecutive loaded samples.
  if(this.state.supine && k>=115 && k<150 && l!==null && h!==null &&
     left!==null && right!==null && Math.min(l,h)<.02 && l+h+left+right>1)
   this.state.missingBrace=(this.state.missingBrace??0)+1;
  else this.state.missingBrace=0;
  if(k===120)console.log('effortSample '+JSON.stringify(r.physicalState.drives.filter(d=>d.region==='left'||d.region==='elbow').map(d=>[d.region,d.torque,d.saturated])));
  if(this.state.missingBrace===8)console.log('missingBrace '+k);
  if(this.state.blocked || this.state.missingBrace>=8 || l===null'''
    code = replace_once(code, before, after)
    start = code.index("   r.setMode('animation',{resumeMotor:true")
    end = code.index('   this.state.done=k;', start)
    code = code[:start]+'''   const placement={position:[root.x,root.y-.98,root.z],rotation:[0,0,0,1]};
   const status=r.recoveryStatus(placement);console.log('returnCheck '+status);
   if(status!=='ready'){r.setMode('passive',{motorHandoff:true});this.state.aborted=k;return;}
   r.setMode('animation',{resumeMotor:true,maxRecoveryDistance:1.1,fade:.32,placement});
'''+code[end:]
    script.write_text(code)
    with (root/'import.log').open('w') as log:
        subprocess.run([build/'judas_model_import_cli', '--recipe', project/'Imports/performer.judasimport'],
                       check=True, stdout=log, stderr=subprocess.STDOUT, timeout=180)
    return project/'lab.judasproj'


def parse(log, name, cold):
    text = log.read_text()
    if cold:
        marker = 'JS: P5_RESTORED '
        assert text.count(marker) == 1, log
        text = text[text.index(marker):]
    def values(key):
        prefix = 'JS: '+key+' '
        return [line[len(prefix):] for line in text.splitlines() if line.startswith(prefix)]
    def rows(key):
        return [json.loads(value) for value in values(key)]
    pivot, rise, motor = rows('pivot'), rows('rise'), rows('motor')
    assert pivot and max(math.dist(a[1:], b[1:]) for a,b in zip(pivot,pivot[1:])) < .06, log
    if not cold:
        fall = rows('fall')
        assert values('hit') == ['20'] and values('selected') == ['BackRise'] and values('supine') == ['true'], log
        assert values('effort') == (['1'] if name == 'clear' else ['0.08']), log
        assert len(fall)>=18 and all(f[5]>4 and f[6]<.12 and f[7]<.45 for f in fall[-18:]), log
        assert math.dist(fall[-1][1:4],pivot[0][1:4])<.015, log
        assert values('clearance') == ['ready'], log
    samples = [r for r in rise if 115 <= r[0] <= 122]
    assert [r[0] for r in samples] == list(range(115,123)), log
    drives, = rows('effortSample')
    assert [d[0] for d in drives] == ['left','elbow'] and all(math.isfinite(d[1]) for d in drives), log
    result = {'max_pivot_step_m': max(math.dist(a[1:],b[1:]) for a,b in zip(pivot,pivot[1:])),
              'palm_impulse_Ns': [min(r[5] for r in samples), min(r[6] for r in samples)],
              'joint_torque_Nm_tick120': [d[1] for d in drives]}
    if name == 'clear':
        assert all(min(r[5:7]) > 1 for r in samples), log
        assert not values('release') and not values('missingBrace') and values('returnCheck') == ['ready'], log
        assert len(motor)>60 and all(row[4] for row in motor[2:]), log
        assert motor[22][3]-motor[-1][3] > .9, log
        t = int(motor[0][0]); positions = {int(p[0]):p[1:] for p in pivot}
        assert t in positions and t-1 in positions and math.dist(positions[t],positions[t-1]) < .001, log
        result.update(motor_tick=t, walk_m=motor[22][3]-motor[-1][3])
    else:
        assert all(min(r[5:7]) < .02 and sum(r[5:9]) > 1 for r in samples), log
        assert values('missingBrace') == ['122'] and values('release') == ['122'], log
        assert not motor and not values('returnCheck'), log
        state, = rows('afterRelease')
        assert state['mode']=='passive' and state['drives'] and all(d['torque']==0 for d in state['drives']), log
        result.update(release_tick=122, mode=state['mode'])
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=lambda x: Path(x).resolve())
    parser.add_argument('output', type=lambda x: Path(x).resolve())
    parser.add_argument('--size', default='1280x720', choices=('1280x720','1920x1080'))
    parser.add_argument('--graphics', default='opengl', choices=('opengl','vulkan'))
    args = parser.parse_args();args.output.mkdir(parents=True)
    project = prepare(args.build,args.output)
    results = {}
    for name in ('clear','weak'):
        out = args.output/name;out.mkdir()
        env = dict(os.environ, SDL_AUDIODRIVER='dummy', JUDAS_ENGINE_ROOT=str(ROOT),
                   JUDAS_GRAPHICS=args.graphics, JUDAS_WINDOW_SIZE=args.size,
                   XDG_DATA_HOME=str(out/'data'), XDG_CONFIG_HOME=str(out/'config'),
                   XDG_CACHE_HOME=str(out/'cache'), XDG_STATE_HOME=str(out/'state'))
        for cold in (False,True):
            kind = 'cold' if cold else 'fresh'
            route = out/(kind+'.route')
            commands = 'LOAD_SLOT test-p5 2\nWAIT_SERVICES save 30000 2\n' if cold else (
                'ACTION run 1 15 24\nACTION strike 1 20 23\nSAVE_SLOT test-p5 250\nWAIT_SERVICES save 30000 270\n'+
                ('ACTION jump 1 0 2\n' if name == 'weak' else ''))
            route.write_text(f'FRAMES {530 if cold else 780}\nFRAME_SECONDS 0.016666667\n'+commands+
                             'EXPECT_VIEWPORT '+args.size.replace('x',' ')+' 30\n')
            log=out/(kind+'.log')
            with log.open('w') as stream:
                subprocess.run([args.build/'judas',project],cwd=ROOT,env=dict(env,JUDAS_TEST_SCRIPT=str(route)),
                               stdout=stream,stderr=subprocess.STDOUT,timeout=180,check=True)
            results[name+'_'+kind] = parse(log,name,cold)
            print(name,kind,results[name+'_'+kind],flush=True)
    # Both runs receive the same impact and settle to the same physical pose;
    # the only intended intervention is the preconfigured arm effort.
    def fall(name):
        prefix = 'JS: fall '
        return [json.loads(line[len(prefix):]) for line in (args.output/name/'fresh.log').read_text().splitlines()
                if line.startswith(prefix)]
    a,b = fall('clear'),fall('weak')
    assert len(a)==len(b) and all(all(abs(x-y)<1e-6 for x,y in zip(p,q)) for p,q in zip(a,b))
    assert results['weak_fresh']['joint_torque_Nm_tick120'][0] < .5*results['clear_fresh']['joint_torque_Nm_tick120'][0]
    for name in ('clear','weak'):
        def pivots(kind):
            text = (args.output/name/(kind+'.log')).read_text()
            if kind == 'cold':
                text = text[text.index('JS: P5_RESTORED '):]
            return [json.loads(line[len('JS: pivot '):]) for line in text.splitlines()
                    if line.startswith('JS: pivot ')]
        uninterrupted = {int(p[0]):p[1:] for p in pivots('fresh')}
        resumed = pivots('cold')
        assert len(resumed)>=10 and all(int(p[0]) in uninterrupted and
               math.dist(uninterrupted[int(p[0])],p[1:]) < 1e-5 for p in resumed[:10])
        for key in ('palm_impulse_Ns','joint_torque_Nm_tick120'):
            assert all(abs(x-y)<1e-5 for x,y in zip(results[name+'_fresh'][key],results[name+'_cold'][key]))
    (args.output/'results.json').write_text(json.dumps(results,indent=2)+'\n')


if __name__=='__main__':
    main()
