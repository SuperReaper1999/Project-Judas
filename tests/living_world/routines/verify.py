"""Exercise the game through input, including fresh-process continuation."""
import json
import math


def samples(text):
    rows = [json.loads(line[12:]) for line in text.splitlines() if line.startswith('JS: VILLAGE ')]
    assert len(rows)==len({r['tick'] for r in rows})
    return {r['tick']:r for r in rows}


def verify(folder,editor,play):
    start=samples(editor)
    assert start[75]['parcel']=='301' and start[240]['parcel']=='302'
    assert start[240]['people'][0]['worked']>0 and start[390]['actions'][0]=='eat'
    day=play('day','TAP K 510\nWAIT_SERVICES save 12000 513',1665,990)
    rows=samples(day)
    assert day.count('JS: OUTCOME fulfilled')==1 and rows[240]==start[240]
    assert rows[390]['people'][0]['worked']==rows[510]['people'][0]['worked']
    assert rows[390]['people'][0]['hunger']<rows[465]['people'][0]['hunger']
    assert rows[555]['people'][0]['hunger']<100
    assert rows[720]['people'][0]['worked']>rows[510]['people'][0]['worked']
    for i,(x,y) in enumerate([(-9,-3),(5,3)]):
        night=[r for t,r in rows.items() if 720<=t<=1200]
        assert len({r['people'][i]['worked'] for r in night})==1
        assert any(r['actions'][i]=='sleep' and r['people'][i]['fatigue']<500 and
                   math.hypot(r['positions'][i]['x']-x,r['positions'][i]['y']-y)<.12 for r in night)
        assert rows[1650]['people'][i]['worked']>rows[1200]['people'][i]['worked']
    def resume(before,cut,end):
        slot,=(folder/'data').rglob('village.save')
        saved=slot.read_bytes()
        text=play('restore'+str(cut),'TAP L 3\nWAIT_SERVICES save 12000 6',end-cut+15,end-cut-15)
        assert slot.read_bytes()==saved and text.count('JS: VILLAGE_RESTORED')==1
        after=samples(text)
        for t in range(cut+15,end+1,15):
            assert before[t]==after[t],(t,before[t],after[t])
        return text
    assert 'JS: OUTCOME' not in resume(rows,510,1650)
    late=play('late','TAP T 80\nTAP K 240\nWAIT_SERVICES save 12000 243',555,375)
    missed=samples(late)
    assert missed[240]['actions'][0]=='sleep' and missed[240]['parcel']=='301'
    assert missed[300]['goal']['status']=='expired' and missed[375]['targets'][1]=='105'
    assert missed[540]['book']['sequence']==1 and missed[540]['parcel']=='301'
    assert late.count('JS: OUTCOME expired')==resume(missed,240,540).count('JS: OUTCOME expired')==1
    closed=samples(play('closure','TAP D 255\nTAP D 315\nTAP H 360',495,285))
    assert closed[270]['closed'] and closed[270]['actions'][0]=='wait'
    assert closed[270]['people'][0]['worked']==closed[315]['people'][0]['worked']
    assert not closed[345]['closed'] and closed[345]['people'][0]['worked']>closed[315]['people'][0]['worked']
    assert closed[375]['actions'][0]=='eat' and rows[375]['actions'][0]=='work'
    print(folder.name,'day, sleep, return to work, missed meal, closure and two cold loads passed',flush=True)
