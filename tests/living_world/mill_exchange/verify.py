"""Qualify the single cross-mill lot through native player processes and disk saves."""
import argparse
import json
import math
import os
from pathlib import Path
import subprocess
import sys

parser = argparse.ArgumentParser(description=__doc__)
for name in ('player', 'project', 'out'):
    parser.add_argument(name, type=Path)
parser.add_argument('--graphics', choices=('opengl', 'vulkan'), default=os.getenv('JUDAS_GRAPHICS', 'opengl'))
parser.add_argument('--size', choices=('640x360', '1280x720', '1920x1080'),
                    default=os.getenv('JUDAS_WINDOW_SIZE', '1280x720'))
args = parser.parse_args()
player, project, out = (p.resolve() for p in (args.player, args.project, args.out))
out.mkdir(parents=True)


def taps(ticks):
    return ''.join(f'TAP F {t}\n' for t in ticks)


def play(name, frames, commands, game=project):
    route=out/(name+'.route')
    route.write_text(f'FRAMES {frames}\nFRAME_SECONDS 0.016666667\nLOG_EVERY 3000\n'
                     + 'EXPECT_VIEWPORT '+args.size.replace('x',' ')+' 1\n'+commands)
    env = dict(os.environ, JUDAS_TEST_SCRIPT=str(route), JUDAS_GRAPHICS=args.graphics,
               JUDAS_WINDOW_SIZE=args.size, XDG_DATA_HOME=str(out/'data'),
               XDG_CONFIG_HOME=str(out/'config'), XDG_CACHE_HOME=str(out/'cache'),
               XDG_STATE_HOME=str(out/'state'), SDL_AUDIODRIVER='dummy')
    log=out/(name+'.log')
    err=out/(name+'.err')
    with log.open('w') as stream,err.open('w') as errors:
        subprocess.run([player,game],env=env,stdout=stream,stderr=errors,check=True,timeout=360)
    logs = log.read_text()
    diagnostics = logs + '\n' + err.read_text()
    marker = 'created Vulkan device' if args.graphics == 'vulkan' else 'created OpenGL'
    assert any(line.startswith('[Graphics] '+marker) for line in diagnostics.splitlines()), (name, args.graphics)
    assert not any(e in diagnostics.lower() for e in ('script fault','script exception'))
    lines = logs.splitlines()
    def events(prefix):
        return [json.loads(l[len(prefix):]) for l in lines if l.startswith(prefix)]
    mills={m['tick']:m for m in events('JS: MILL ')}
    orders={m['order']['lot']['tick']:m for m in events('JS: EXCHANGE ')}
    assert mills and (game!=project or mills.keys()==orders.keys())
    for t,order in orders.items():
        check_goods(mills[t],order)
    return mills,orders,events('JS: MILL_AGREED '),events('JS: MILL_EXCHANGED ')


def check_goods(mill,order):
    # Independent counts from recorded receipt owners and every local pantry / diner.
    lot=order['order']['lot']
    assert (lot['id'],lot['left'],lot['right'])==('west-central','301','1301')
    paid=int(lot['receipt'] is not None)
    grain=timber=production=meals=0
    for i,row in enumerate(mill['rows']):
        town=row['town']
        sold=sum(p['receipt'] is not None for p in town['lots'])
        grower,=town['vale']['people']
        net=paid if i==1 else -paid if i==0 else 0
        stock=town['vale']['stock']
        assert 0<=stock==1+grower['work']//90-grower['meals']-sold+net<=3
        held=sold-net
        if i<2:
            assert held==order['timber'][i] and row['near'] and row['remote']==[0,0]
        assert 0<=held and 0<=sold-len(town['meals'])
        grain+=stock+sold-len(town['meals'])
        timber+=held+3-sold
        production+=grower['work']//90
        meals+=grower['meals']+len(town['meals'])
    assert timber==18 and grain+meals==6+production
    goal,=order['plan']['goals']
    assert (goal['status']=='fulfilled')==bool(paid)
    if paid:
        assert goal['ended']==lot['receipt'] and lot['accepted']<lot['receipt']
        assert order['book']['records'][0]['kind']=='traded'


def compare(s,other):
    # Same schedule and fixed tick, including the restored capsule poses.
    for k in ('tick','x','full','body','abstract','peak'):assert s[k]==other[k],k
    for r,a in zip(s['rows'],other['rows'],strict=True):
        for k in ('near','returns','remote','physical','supported','town','agents','choices'):
            assert r[k]==a[k],k
        for p,q in zip(r['pos'],a['pos'],strict=True):
            assert math.dist([p[k] for k in 'xyz'],[q[k] for k in 'xyz'])<.002


ticks=[180,450,720,822,999,1200,1338,1356,1500,1650,1800,2010]
home='TAP Space 0\n'  # Keep the same West camera for the P14 control.
normal,orders,agreement,swap=play('scheduled',2013,home+taps(ticks)+'TAP K 920\nWAIT_SERVICES save 30000 922\n')
accepted,=agreement
receipt,=swap
assert normal.keys()==set(ticks) and normal[999]['x']==0
assert accepted['tick']<receipt['tick'] and len(accepted['participants'])==2
for event in (accepted,receipt):
    for i,r in enumerate(event['participants']):
        assert r['id']==('301','1301')[i] and r['choice']=={'action':'trade','target':'west-central'}
        assert r['supported'] and math.hypot(r['pos']['x']-(55,56.3)[i],r['pos']['z']+8)<.12
assert [(r['grain'],r['timber']) for r in accepted['participants']]==[(2,1),(1,1)]
assert [(r['grain'],r['timber']) for r in receipt['participants']]==[(1,2),(2,0)]
def west(t):return normal[t]['rows'][0]['pos'][0]['x']
assert west(450)<-8 and 0<west(822)<10 and 15<west(999)<30 and 35<west(1200)<45
assert orders[999]['arrived']==[False,True] and orders[999]['order']['lot']['accepted'] is None
assert west(2010)<0 and orders[2010]['order']['lot']['receipt']==receipt['tick']
for t in (822,999,1200,1338,1356):
    assert all(r['town']['lots'][1]['accepted'] is None for r in normal[t]['rows'][:2])
full,full_orders,a,b=play('detailed',2013,home+'TAP C 0\n'+taps(ticks))
assert a==agreement and b==swap and full_orders==orders
for t in ticks:
    for i in (0,1):assert normal[t]['rows'][i]==full[t]['rows'][i]

prior=out/'p14'
subprocess.run([sys.executable,'-B',Path(__file__).resolve().parents[1]/'mill_gate/prepare.py',prior],check=True)
base,_,_,_=play('p14',2013,taps(ticks),prior/'Community.judasproj')
for t in ticks:assert base[t]['rows'][2:]==normal[t]['rows'][2:]
refused,refused_orders,a,b=play('declined',1833,home+'TAP H 1000\n'+taps([999,1500,1830]))
assert not a and not b and refused[999]==normal[999]
meeting=refused_orders[1500]
assert meeting['arrived']==[True,True] and meeting['book']['records'][0]['kind']=='missed'
assert [r['choices'][0]['action'] for r in refused[1500]['rows'][:2]]==['trade','wait']
assert refused_orders[1830]['plan']['goals'][0]['status']=='expired'
assert refused_orders[1830]['order']['lot']['accepted'] is None

slot,=(out/'data').rglob('mill.save')
load='TAP L 3\nWAIT_SERVICES save 30000 5\n'
def load_offset(name):
    m,_,_,_=play(name,10,load+taps([7]))
    return next(iter(m))-7
original=slot.read_bytes()
offset=load_offset('clock')
assert 900<offset<930 and slot.read_bytes()==original
points=[999,1200,1356,1500,1800,2010]
cold,co,a,b=play('cold-route',2013-offset,load+taps([t-offset for t in points]))
assert a==agreement and b==swap and slot.read_bytes()==original
for t in points:
    compare(normal[t],cold[t])
    assert orders[t]==co[t]
# Save the exact one-tick window after both residents agreed but before the swap.
save_frame=accepted['tick']-offset-1
for attempt in range(3):
    # The asynchronous save service can publish on an adjacent tick. Restart
    # from the same private mid-route slot and align to the actual restored tick.
    if attempt: slot.write_bytes(original)
    name=f'agreement-clock-{attempt}'
    play(f'save-agreement-{attempt}',save_frame+5,load+
         f'TAP K {save_frame}\nWAIT_SERVICES save 30000 {save_frame+1}\n'+taps([save_frame+3]))
    agreed_bytes=slot.read_bytes()
    agreed_offset=load_offset(name)
    restored,=[int(l.split()[-1]) for l in (out/(name+'.log')).read_text().splitlines()
               if l.startswith('JS: MILL_RESTORED ')]
    if restored==accepted['tick']: break
    save_frame+=accepted['tick']-restored
else: raise AssertionError('Could not capture the one-tick agreed, unpaid slot')
agreed,agreed_orders,a,b=play('cold-agreement',1503-agreed_offset,load+taps([1500-agreed_offset]))
assert not a and b==swap and slot.read_bytes()==agreed_bytes
compare(normal[1500],agreed[1500])
assert orders[1500]==agreed_orders[1500]
# Write a settled slot and prove another process cannot pay the receipt again.
target=1500-agreed_offset
play('save-settled',target+5,load+f'TAP K {target}\nWAIT_SERVICES save 30000 {target+2}\n'+taps([target+3]))
settled=slot.read_bytes()
post=load_offset('settled-clock')
assert post>1400 and settled!=original
again,ao,a,b=play('cold-receipt',2013-post,load+taps([t-post for t in (1650,2010)]))
assert not a and not b and slot.read_bytes()==settled
for t in (1650,2010):
    compare(normal[t],again[t])
    assert orders[t]==ao[t]
report=dict(graphics=args.graphics,size=args.size,departure=orders[2010]['order']['departure'],agreement=accepted,receipt=receipt,
            decline=meeting['book'],midRouteColdTicks=points,agreementColdTick=accepted['tick'],paidColdTicks=[1650,2010],westReturnX=west(2010))
(out/'market.json').write_text(json.dumps(report,indent=2)+'\n')
print('Native physical exchange, bilateral refusal, inventory conservation, P14 controls and three cold slots passed.')
