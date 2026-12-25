"""Paired presented intervals. Separate main-thread fixed-step attribution."""
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess
import sys

game,out=map(lambda x:Path(x).resolve(),sys.argv[1:3])
out.mkdir(parents=True)
result={'player':hashlib.sha256((game/'judas').read_bytes()).hexdigest(),'runs':{}}


def stats(values):
    xs=sorted(values)
    def pct(p):
        return round(xs[math.ceil(p*len(xs))-1],4)
    longest=streak=0
    for x in values:
        streak=streak+1 if x>8.33 else 0
        longest=max(longest,streak)
    return dict(n=len(xs),p50=pct(.5),p95=pct(.95),p99=pct(.99),max=max(xs),
                misses=sum(x>8.33 for x in xs),slow=sum(x>16.67 for x in xs),streak=longest)


def run(api,size,full,index,profile=False):
    name=f'{api}-{size}-{index}-'+('all' if full else 'scheduled')
    path=out/name
    path.mkdir()
    route=path/'route'
    route.write_text('FRAMES 1080\nFRAME_SECONDS 0.016666667\nPRESENT_ALL\nLOG_EVERY 60\n'+
                     ('TAP C 3\n' if full else '')+'TAP A 90\n')
    env=dict(os.environ,SDL_AUDIODRIVER='dummy',JUDAS_ENGINE_ROOT=str(game/'engine'),
             JUDAS_TEST_SCRIPT=str(route),JUDAS_GRAPHICS=api,JUDAS_WINDOW_SIZE=size,
             XDG_DATA_HOME=str(path/'data'),XDG_CONFIG_HOME=str(out/'config'),__GL_SYNC_TO_VBLANK='0')
    if profile:
        env.update(JUDAS_PROFILE='1',JUDAS_PROFILE_DEPTH='8',JUDAS_PROFILE_SCRIPTS='1',
                   JUDAS_PROFILE_OUTPUT=str(path/'trace.json'))
    with (path/'out').open('w') as log,(path/'err').open('w') as err:
        subprocess.run(['/usr/bin/time','-f','rssKiB=%M',game/'judas',game/'game.judasproj'],
                       cwd=path,env=env,stdout=log,stderr=err,timeout=120,check=True)
    lines=(path/'err').read_text().splitlines()
    rows=[dict(word.split('=',1) for word in line.split() if '=' in word)
          for line in lines if line.startswith('[HarnessPresent]')]
    assert len(rows)==1080 and all(r['width']+'x'+r['height']==size and float(r['discarded'])==0
                                   and float(r['clipped'])==0 and int(r['steps'])==1 for r in rows)
    end=[json.loads(l[11:]) for l in (path/'out').read_text().splitlines() if l.startswith('JS: SURVEY ')][-1]
    assert end['tick']==1080 and all(a['receipts'][1] for a in end['rows'])
    metrics=dict(rssKiB=int(next(l[7:] for l in lines if l.startswith('rssKiB='))),
                 body=end['body'],abstract=end['abstract'],peak=end['peak'])
    for label,lo,hi in [('startup',1,59),('route',60,1079),('out',90,379),('east',400,619),('home',940,1079)]:
        window=[r for r in rows if lo<=int(r['frame'])<=hi]
        metrics[label]=stats([float(r['intervalMs']) for r in window])
    if profile:
        frames=json.loads((path/'trace.json').read_text())['frames']
        metrics['fixed']=stats([sum(s['end_ns']-s['start_ns'] for s in f['fixed']['steps'])/1e6
                                for f in frames if f['fixed']['steps']])
    result['runs'][name]=metrics
    (out/'results.json').write_text(json.dumps(result,indent=2))
    print(name,metrics.get('fixed',metrics['route']),flush=True)


for api in ['opengl','vulkan']:
    for size in ['1280x720','1920x1080']:
        for i in range(2):
            for full in [i==0,i!=0]:
                run(api,size,full,i)
for full in [True,False]:
    run('opengl','1280x720',full,'profile',True)
