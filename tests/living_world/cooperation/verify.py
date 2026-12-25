"""Compare actual decisions, arrival, consumption and restored work in separate players."""
import json
import math


def samples(text):
    prefix = 'JS: GARDEN '
    data = [json.loads(line[len(prefix):]) for line in text.splitlines() if line.startswith(prefix)]
    rows = {row['tick']:row for row in data}
    assert len(rows)==len(data)>0
    for row in data:
        j=row['job']
        done=j and j['status']=='done'
        assert row['seed']==('104' if done else '302')
        assert row['thanks']['sequence']==int(bool(done))
        if done:
            assert j['progress']==90 and j['ended']==j['last']
            assert row['thanks']['records']==[dict(target='302',tick=j['ended'],sequence=1,
                                                 kind='helped',trust=.5)]
        if j and j['last']==row['tick']:
            assert row['actions']==['plant','plant']
            for p,x in zip(row['positions'],[-4,-5.4]):
                assert math.hypot(p['x']-x,p['y']+3)<.12
    return rows


def verify(folder,editor,play):
    base=samples(editor)
    assert editor.count('JS: GARDEN_PLANTED')==1
    assert base[150]['actions']==['plant','plant'] and base[150]['job']['progress']==0
    assert 0<base[240]['job']['progress']<base[270]['job']['progress']<90
    assert base[360]['actions']==['work','work'] and base[360]['seed']=='104'
    for cut in (240,360):
        full=play('save'+str(cut),f'TAP K {cut}\nWAIT_SERVICES save 12000 {cut+3}',460,cut)
        assert full.count('JS: GARDEN_PLANTED')==1
        assert samples(full)==base
        slot,=(folder/'data').rglob('garden.save')
        original=slot.read_bytes()
        loaded=play('load'+str(cut),'TAP L 3\nWAIT_SERVICES save 12000 6',470-cut,435-cut)
        assert loaded.count('JS: GARDEN_RESTORED')==1 and slot.read_bytes()==original
        assert loaded.count('JS: GARDEN_PLANTED')==(1 if cut==240 else 0)
        resumed=samples(loaded)
        for tick in range(cut+15,451,15):
            assert resumed[tick]==base[tick],(tick,resumed[tick],base[tick])
    for name,key in [('distrust','C'),('fatigue','T')]:
        run=play(name,'TAP '+key+' 15',385,270)
        rows=samples(run)
        assert rows[150]['job']['status']=='declined' and rows[375]['job']['progress']==0
        assert rows[150]['history']['records'][0]['kind']==('missed' if key=='C' else 'kept')
        assert 'JS: GARDEN_PLANTED' not in run
    interrupted=play('interrupt','TAP T 250',690,360)
    resumed=samples(interrupted)
    assert resumed[360]['actions'][1]=='sleep'
    assert 0<resumed[285]['job']['progress']==resumed[390]['job']['progress']<90
    assert resumed[675]['seed']=='104' and interrupted.count('JS: GARDEN_PLANTED')==1
    cancelled=play('cancel','TAP D 250\nTAP D 295',690,375)
    rows=samples(cancelled)
    assert not rows[675]['closed'] and rows[675]['job']['status']=='cancelled'
    assert 0<rows[270]['job']['progress']==rows[675]['job']['progress']<90
    assert 'JS: GARDEN_PLANTED' not in cancelled
    print(folder.name,'paired work, two refusals, interruption, closure and two cold loads passed',flush=True)
