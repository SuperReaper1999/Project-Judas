"""Exercise Long Valley through the normal native player with isolated saves."""
import argparse
import math
import os
from pathlib import Path
import subprocess

from verify import samples

parser = argparse.ArgumentParser(description=__doc__)
for name in ('player','project','out'):
    parser.add_argument(name,type=Path)
parser.add_argument('--graphics',choices=('opengl','vulkan'),default='opengl')
parser.add_argument('--size',choices=('1280x720','1920x1080'),default='1280x720')
args = parser.parse_args()
player,project,out = (p.resolve() for p in (args.player,args.project,args.out))
out.mkdir(parents=True)


def play(name,frames,commands):
    route=out/(name+'.route')
    route.write_text(f'FRAMES {frames}\nFRAME_SECONDS .05\nLOG_EVERY 5000\n'
                     +'EXPECT_VIEWPORT '+args.size.replace('x',' ')+' 1\n'+commands)
    env=dict(os.environ,JUDAS_TEST_SCRIPT=str(route),JUDAS_GRAPHICS=args.graphics,
             JUDAS_WINDOW_SIZE=args.size,XDG_DATA_HOME=str(out/'data'),
             XDG_CONFIG_HOME=str(out/'config'),XDG_CACHE_HOME=str(out/'cache'),
             XDG_STATE_HOME=str(out/'state'),SDL_AUDIODRIVER='dummy')
    log,err=out/(name+'.log'),out/(name+'.err')
    with log.open('w') as stdout,err.open('w') as stderr:
        subprocess.run([player,project],env=env,stdout=stdout,stderr=stderr,check=True,timeout=360)
    text=log.read_text()+err.read_text()
    marker='created Vulkan device' if args.graphics=='vulkan' else 'created OpenGL'
    assert '[Graphics] '+marker in text
    assert not any(fault in text.lower() for fault in ('script fault','script exception','typeerror:','referenceerror:'))
    assert text.count('JS: SURVEY_RESTORED')==int(name=='cold')
    return samples(text,8)


# Save while other towns have between one and three pending steps. Continue in
# the same process, then compare a separate process against those exact ticks.
tour='TAP A 10\n'
scheduled=play('scheduled',781,tour+'TAP K 101\nWAIT_SERVICES save 30000 104\n'
               +f'SCREENSHOT 380 {out}/east.png\n')
slot,=(out/'data').rglob('survey.save')
saved=slot.read_bytes()
cold=play('cold',700,'TAP L 3\nWAIT_SERVICES save 30000 6\n')
assert slot.read_bytes()==saved
assert set(scheduled)==set(range(60,2341,60))
for tick in range(360,2341,60):
    assert scheduled[tick]==cold[tick],tick

detailed=play('detailed',781,tour+'TAP C 0\n')
assert scheduled.keys()==detailed.keys()
assert scheduled[1140]['x']==504 and scheduled[2340]['x']==0
seen=set()
max_error=0
for tick,s in scheduled.items():
    d=detailed[tick]
    assert d['x']==s['x'] and d['abstract']==0
    for i,(a,b) in enumerate(zip(s['rows'],d['rows'],strict=True)):
        if a['near']:
            seen.add(i)
        lag=tick-a['v']['tick']
        error=max(math.dist([p[k] for k in 'xy'],[q[k] for k in 'xy'])
                  for p,q in zip(a['pos'],b['pos'],strict=True))
        # Physical positions are sampled before integration. Use the original
        # survey's spatial tolerance and check outcomes separately.
        assert error<.32,(tick,i,error)
        if not lag:
            for field in ('receipts','meals','goal','trust'):
                assert a[field]==b[field],(tick,i,field)
            assert a['v']['stock']==b['v']['stock']
            grower=a['v']['people'][0]
            control=b['v']['people'][0]
            assert abs(grower['work']-control['work'])<=1
            assert grower['meals']==control['meals'] and grower['hunger']==control['hunger']
        max_error=max(max_error,error)
        if tick==1500:
            assert a['receipts']==b['receipts'] and all(a['receipts'])
            assert a['meals']==b['meals'] and len(a['meals'])==2
            assert a['goal']==b['goal']=='fulfilled' and a['v']['stock']==b['v']['stock']==3
assert seen==set(range(8))
last=scheduled[2340]
assert last['peakRemote']==8 and last['peak']<=9
assert last['body']<detailed[2340]['body']*.15
print(args.graphics,args.size,'16 residents, 16 deliveries, 16 recipient meals, 34 cold samples',
      'pair steps',last['body'],last['abstract'],'peak',last['peak'],last['peakRemote'],
      'max position delta',max_error)
