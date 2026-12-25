"""Compare actual settlements across Editor Play, independent players and cold loads."""
import json


def samples(text):
    rows={}
    for line in text.splitlines():
        if not line.startswith('JS: PACT '):
            continue
        row=json.loads(line[9:])
        s=row['s']
        v=s['vale']
        r,=v['people']
        a,b=s['lots']
        sent=sum(p['receipt'] is not None for p in [a,b])
        assert row['tick']==v['tick']==s['plan']['tick']==s['book']['tick']==a['tick']==b['tick']
        assert row['tick'] not in rows
        assert 0<=v['stock']==1+r['work']//90-r['meals']-sent<=3
        assert 0<=sent-len(s['meals'])<=1
        assert s['book']['sequence']==1+sent+int(s['plan']['goals'][0]['status']=='expired')
        rows[row['tick']]=row
    return rows


def verify(folder,editor,play):
    base=samples(editor)
    assert base[15]['s']['vale']['stock']==0 and base[150]['s']['vale']['stock']==0
    assert base[210]['s']['vale']['stock']==1 and base[210]['actions']==['grow','wait']
    assert base[300]['actions']==['travel','travel'] and base[300]['s']['vale']['stock']==2
    first=base[345]['s']
    assert first['vale']['stock']==1 and first['plan']['goals'][0]['status']=='fulfilled'
    assert first['lots'][0]['receipt']==first['plan']['goals'][0]['ended']
    assert len(base[450]['s']['meals'])==1
    full=samples(play('full','',1510,1200))
    assert all(full[t]==base[t] for t in base)
    end=full[1500]['s']
    assert len(end['meals'])==2 and end['book']['records'][0]['trust']>.7,end
    assert end['lots'][1]['accepted']>end['meals'][0]+400
    for cut in (150,300,360,600):
        before=samples(play('save'+str(cut),f'TAP K {cut}\nWAIT_SERVICES save 12000 {cut+3}',cut+30,cut))
        assert before[cut]==full[cut]
        slot,=(folder/'data').rglob('pact.save')
        original=slot.read_bytes()
        loaded=play('load'+str(cut),'TAP L 3\nWAIT_SERVICES save 12000 6',1520-cut,1470-cut)
        assert loaded.count('JS: PACT_RESTORED')==1 and slot.read_bytes()==original
        resumed=samples(loaded)
        for tick in range(cut+15,1501,15):
            assert resumed[tick]==full[tick],(tick,resumed[tick],full[tick])
    broken=samples(play('broken','TAP D 270\nTAP D 480\nTAP K 465\nWAIT_SERVICES save 12000 468',990,945))
    loaded=samples(play('brokenload','TAP L 3\nWAIT_SERVICES save 12000 6\nTAP D 30',560,500))
    for rows in (broken,loaded):
        state=rows[975]['s']
        assert not state['closed'] and state['plan']['goals'][0]['status']=='expired'
        assert state['book']['records'][0]['trust']<0 and state['book']['sequence']==2
        assert not state['meals'] and all(p['receipt'] is None for p in state['lots'])
        assert any(row['s']['vale']['stock']>=2 and row['actions']==['trade','wait']
                   for t,row in rows.items() if t>500)
    frost=samples(play('frost','TAP T 90\nTAP T 135',460,390))
    assert frost[105]['s']['vale']['people'][0]['work']==frost[120]['s']['vale']['people'][0]['work']
    assert first['lots'][0]['receipt']<frost[450]['s']['lots'][0]['receipt']<450
    print(folder.name,'two trades, production pause, breach, refusal and five cold loads passed',flush=True)
