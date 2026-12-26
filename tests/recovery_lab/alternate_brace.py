"""Contact-driven asymmetric brace after one tested gameplay fall.

Reuses P5's generated rig, physical contact/refusal gate and guarded return;
this is an experimental game-layer fixture, not a general recovery policy.
"""
import argparse
import json
import math
import os
from pathlib import Path
import subprocess
import sys

import hand_support as p5


def prepare(build, root):
    project = p5.prepare(build,root)
    script = project.parent/'Assets/scripts/lab.js'
    code = script.read_text()
    code = p5.replace_once(code,
        "this.state.live ? (input.held('jump') ? .08 : 1)",
        "this.state.live ? (input.held('jump') ? .08 : input.held('run') ? .65 : 1)")
    code = p5.replace_once(code, '   this.state.live=a.info.clip===\'Idle\';',
        "   this.state.live=a.info.clip==='Idle';this.state.allowAlternate=input.held('interact');")
    code = p5.replace_once(code,
        'tick:this.state.tick,live:this.state.live,chosen:this.state.chosen',
        'tick:this.state.tick,live:this.state.live,chosen:this.state.chosen,asym:this.state.asym,adapted:this.state.adapted')
    point = "  const left=r.contactImpulse('SoleA',floor),right=r.contactImpulse('SoleB',floor);"
    code = p5.replace_once(code,point,point+'''
  // This rig's observed asymmetric press: a loaded B palm and an unloaded A
  // palm for four consecutive samples. Adjust B's existing bounded drives;
  // do not alter physical poses, apply forces, or guess a hand contact.
  if(this.state.allowAlternate && this.state.supine && k>=60 && k<105 &&
     l!==null && h!==null && l<.02 && h>.1)this.state.asym=(this.state.asym??0)+1;
  else this.state.asym=0;
  if(this.state.asym===4 && !this.state.adapted){
   this.state.adapted=true;
   this.state.regions=this.state.regions.map(j=>j.id==='right'||j.id==='otherElbow'?{...j,effortWeight:.7}:j);
   if(!r.configurePhysical({solverDrives:true,regions:this.state.regions}))throw Error('alternate drive configuration');
   console.log('ALTERNATE '+JSON.stringify([k,l,h]));
  }
  if(k>=70 && k<=150)console.log('braceDrives '+JSON.stringify([k,...r.physicalState.drives.filter(d=>d.region==='left'||d.region==='elbow'||d.region==='right'||d.region==='otherElbow').map(d=>d.torque)]));
''')
    script.write_text(code)
    return project


def records(text,key):
    prefix='JS: '+key+' '
    return [json.loads(line[len(prefix):]) for line in text.splitlines() if line.startswith(prefix)]


def verify(log, case, cold):
    text=log.read_text()
    if cold:
        marker='JS: P5_RESTORED '
        assert text.count(marker)==1, log
        text=text[text.index(marker):]
    def lines(key):
        prefix='JS: '+key+' '
        return [line[len(prefix):] for line in text.splitlines() if line.startswith(prefix)]
    rows=lambda key:records(text,key)
    pivot,rise,motor=rows('pivot'),rows('rise'),rows('motor')
    assert pivot and max(math.dist(a[1:],b[1:]) for a,b in zip(pivot,pivot[1:]))<.06,log
    if not cold:
        fall=rows('fall')
        assert lines('hit')==['20'] and lines('selected')==['BackRise'] and lines('supine')==['true'],log
        assert lines('effort')==[{'clear':'1','severe':'0.08','modest':'0.65','alternate':'0.65'}[case]],log
        assert len(fall)>=18 and all(r[5]>4 and r[6]<.12 and r[7]<.45 for r in fall[-18:]),log
        assert math.dist(fall[-1][1:4],pivot[0][1:4])<.015 and lines('clearance')==['ready'],log
    alt=rows('ALTERNATE')
    if case=='alternate':
        assert len(alt)==1 and alt[0][0]==70 and alt[0][1]<.02 and alt[0][2]>.1,log
        if cold:
            restored,=rows('P5_RESTORED')
            assert 0<restored['asym']<4 and not restored.get('adapted',False),log
        drives=rows('braceDrives');assert len(drives)==81,log
        # The observation at k=70 precedes reconfiguration; all later reports
        # are solved efforts under B's bounded 70%-weight authored caps.
        assert all(math.isfinite(x) and x>=0 for row in drives for x in row[1:]),log
        assert all(len(row)==5 and row[1]<=310*.65+.01 and row[2]<=230*.65+.01 and
                   row[3]<=310*.7+.01 and row[4]<=230*.7+.01 for row in drives if row[0]>70),log
    else:
        assert not alt,log
    result={'max_pivot_step_m':max(math.dist(a[1:],b[1:]) for a,b in zip(pivot,pivot[1:]))}
    if case=='severe':
        assert lines('missingBrace')==['122'] and lines('release')==['122'],log
        assert not motor and not lines('returnCheck'),log
        state,=rows('afterRelease');assert state['mode']=='passive' and state['drives'] and all(d['torque']==0 for d in state['drives']),log
        result.update(mode='passive',release_tick=122)
    else:
        assert not lines('release') and lines('returnCheck')==['ready'],log
        # Both physically loaded feet and upright trunk must persist through
        # the existing 24-sample acceptance window before guarded takeover.
        assert len(rise)>=24 and all(r[4]>.985 and r[7]>0 and r[8]>0 for r in rise[-24:]),log
        assert len(motor)>60 and all(r[4] for r in motor[2:]) and motor[22][3]-motor[-1][3]>.9,log
        t=int(motor[0][0]);positions={int(p[0]):p[1:] for p in pivot}
        assert t in positions and t-1 in positions and math.dist(positions[t],positions[t-1])<.001,log
        result.update(motor_tick=t,walk_m=motor[22][3]-motor[-1][3])
    return result


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build',type=lambda x:Path(x).resolve());parser.add_argument('output',type=lambda x:Path(x).resolve())
    parser.add_argument('--size',choices=('1280x720','1920x1080'),default='1280x720')
    parser.add_argument('--graphics',choices=('opengl','vulkan'),default='opengl')
    args=parser.parse_args();args.output.mkdir(parents=True);project=prepare(args.build,args.output);results={}
    for case in ('clear','severe','modest','alternate'):
        folder=args.output/case;folder.mkdir()
        env=dict(os.environ,SDL_AUDIODRIVER='dummy',JUDAS_ENGINE_ROOT=str(p5.ROOT),JUDAS_GRAPHICS=args.graphics,JUDAS_WINDOW_SIZE=args.size,
                 XDG_DATA_HOME=str(folder/'data'),XDG_CONFIG_HOME=str(folder/'config'),XDG_CACHE_HOME=str(folder/'cache'),XDG_STATE_HOME=str(folder/'state'))
        for cold in (False,True):
            kind='cold' if cold else 'fresh';route=folder/(kind+'.route')
            commands='LOAD_SLOT test-p6 2\nWAIT_SERVICES save 30000 2\n' if cold else (
                'ACTION run 1 15 24\nACTION strike 1 20 23\nSAVE_SLOT test-p6 220\nWAIT_SERVICES save 30000 235\n'+
                ('ACTION jump 1 0 2\n' if case=='severe' else '')+
                ('ACTION run 1 0 2\n' if case in ('modest','alternate') else '')+
                ('ACTION interact 1 0 2\n' if case in ('severe','alternate') else ''))
            route.write_text(f'FRAMES {560 if cold else 780}\nFRAME_SECONDS 0.016666667\n'+commands+
                             'EXPECT_VIEWPORT '+args.size.replace('x',' ')+' 30\n')
            log=folder/(kind+'.log')
            with log.open('w') as stream:
                subprocess.run([args.build/'judas',project],cwd=p5.ROOT,env=dict(env,JUDAS_TEST_SCRIPT=str(route)),
                               stdout=stream,stderr=subprocess.STDOUT,timeout=180,check=True)
            results[case+'_'+kind]=verify(log,case,cold);print(case,kind,results[case+'_'+kind],flush=True)
    # Validate the same actual fall and a distinct measured B-palm trajectory
    # under the alternate drives, relative to identical 65% A effort without it.
    logs={c:(args.output/c/'fresh.log').read_text() for c in ('clear','severe','modest','alternate')}
    falls=[records(logs[c],'fall') for c in logs]
    assert all(len(a)==len(falls[0]) and all(all(abs(x-y)<1e-6 for x,y in zip(p,q)) for p,q in zip(a,falls[0])) for a in falls[1:])
    supports={c:{int(r[0]):r for r in records(logs[c],'support')} for c in ('modest','alternate')}
    distance=lambda a,b:math.dist([a[k] for k in 'xyz'],[b[k] for k in 'xyz'])
    delta=max(distance(supports['modest'][i][4],supports['alternate'][i][4]) for i in range(71,160))
    assert delta>.02
    braces={c:{int(r[0]):r for r in records(logs[c],'rise')} for c in ('modest','alternate')}
    impulse_delta=abs(braces['modest'][71][6]-braces['alternate'][71][6])
    assert impulse_delta>.1
    results['max_B_palm_trajectory_difference_m']=delta
    results['B_palm_impulse_difference_tick71_Ns']=impulse_delta
    for case in logs:
        cold=(args.output/case/'cold.log').read_text();cold=cold[cold.index('JS: P5_RESTORED '):]
        fresh={int(p[0]):p[1:] for p in records(logs[case],'pivot')};p=records(cold,'pivot')
        assert len(p)>=10 and all(int(q[0]) in fresh and math.dist(fresh[int(q[0])],q[1:])<1e-5 for q in p[:10])
    (args.output/'results.json').write_text(json.dumps(results,indent=2)+'\n')
    print('max B palm alternate-vs-unadjusted displacement',delta,flush=True)


if __name__=='__main__':
    main()
