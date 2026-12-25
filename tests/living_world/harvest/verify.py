"""Exercise production and consumption via real movement in the editor and player."""
import json
import math


def samples(text):
    rows={}
    for line in text.splitlines():
        if not line.startswith('JS: HARVEST '):
            continue
        row=json.loads(line[12:])
        v=row['v']
        assert v['tick']==row['tick'] and row['tick'] not in rows
        assert 0<=v['stock']<=3 and v['stock']==1+sum(r['work']//90-r['meals'] for r in v['people'])
        rows[row['tick']]=row
    return rows


def verify(folder,editor,play):
    base=samples(editor)
    assert base[15]['v']['stock']==0 and base[15]['v']['people'][1]['meals']==1
    assert base[150]['actions']==['grow','grow']
    for pos,x in zip(base[150]['pos'],[-9,-4]):
        assert math.hypot(pos['x']-x,pos['y']+3)<.12
    assert base[150]['v']['people'][0]['work']==88
    assert base[165]['v']['stock']==1 and base[195]['actions']==['eat','grow']
    assert base[255]['v']['people'][0]['meals']==0 and base[270]['v']['people'][0]['meals']==1
    assert base[450]['v']['stock']==3 and base[450]['actions']==['wait','eat']
    for cut in (150,225,285):
        full=play('save'+str(cut),f'TAP K {cut}\nWAIT_SERVICES save 12000 {cut+3}',460,cut)
        assert samples(full)==base
        slot,=(folder/'data').rglob('harvest.save')
        original=slot.read_bytes()
        loaded=play('load'+str(cut),'TAP L 3\nWAIT_SERVICES save 12000 6',470-cut,435-cut)
        assert loaded.count('JS: HARVEST_RESTORED')==1 and slot.read_bytes()==original
        resumed=samples(loaded)
        for tick in range(cut+15,451,15):
            assert resumed[tick]==base[tick],(tick,resumed[tick],base[tick])
    rows=samples(play('drought','TAP D 120\nTAP D 270',600,240))
    assert rows[255]['actions']==['wait','wait'] and rows[255]['v']['stock']==0
    assert [r['work'] for r in rows[135]['v']['people']]==[r['work'] for r in rows[255]['v']['people']]
    assert rows[315]['v']['stock']==1 and rows[585]['v']['people'][0]['meals']==1
    rows=samples(play('lastmeal','TAP D 160\nTAP H 170',420,240))
    assert rows[240]['actions']==['eat','wait'] and rows[240]['v']['stock']==1
    assert [r['meals'] for r in rows[390]['v']['people']]==[1,1] and rows[390]['v']['stock']==0
    print(folder.name,'shortage, crops, meals, full pantry, closure, last meal and three cold loads passed',flush=True)
