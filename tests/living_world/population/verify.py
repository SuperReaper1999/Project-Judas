"""Continuous, cold and all-detailed comparisons on the same survey."""
import json
import math

route='TAP A 90'


def samples(text,count=3):
    period=3 if count==3 else 4
    rows={}
    for line in text.splitlines():
        if not line.startswith('JS: SURVEY '):
            continue
        r=json.loads(line[11:])
        t=r['tick']
        assert t not in rows and r['peak']<=2*count-count//period and r['peakRemote']<=count
        towns=r['rows']
        assert [a['id'] for a in towns]==[str(1000*i+301) for i in range(count)]
        assert sum(a['v']['tick'] for a in towns)==r['body']+r['abstract']
        for i,a in enumerate(towns):
            v=a['v']
            assert 0<=t-v['tick']<period and (a['near'] or abs(i*72-r['x'])>25)
            if a['near']:
                assert v['tick']==t
            else:
                assert (v['tick']-1)%period==i%period
            resident,=v['people']
            sent=sum(x is not None for x in a['receipts'])
            assert v['stock']==1+resident['work']//90-resident['meals']-sent
            assert 0<=sent-len(a['meals'])<=1
        rows[t]=r
    return rows


def verify(folder,editor,play):
    initial=samples(editor)
    assert initial[420]['rows'][0]['near'] and initial[420]['abstract']>800
    full=samples(play('detailed','TAP C 3\n'+route,1510,480))
    run=samples(play('survey',route,1510,480))
    assert run[60]==initial[60]
    assert all(a['near'] for a in full[480]['rows'])
    assert [a['near'] for a in run[480]['rows']]==[False,False,True]
    assert [a['near'] for a in run[960]['rows']]==[True,False,False]
    assert run[1500]['body']<full[1500]['body']*.4
    for t,r in run.items():
        for a,b in zip(r['rows'],full[t]['rows']):
            for p,q in zip(a['pos'],b['pos']):
                assert math.hypot(p['x']-q['x'],p['y']-q['y'])<.32,(t,a,b)
            if t==1500:
                assert a['receipts']==b['receipts'] and a['meals']==b['meals'] and len(a['meals'])==2,(a,b)
                assert a['goal']==b['goal']=='fulfilled' and a['v']['stock']==b['v']['stock']==3
    for cut in (161,481,861):
        saved=play('save'+str(cut),route+
                   f'\nTAP K {cut}\nWAIT_SERVICES save 12000 {cut+3}',cut+30,cut)
        assert samples(saved)[cut//60*60]==run[cut//60*60]
        slot,=(folder/'data').rglob('survey.save')
        original=slot.read_bytes()
        commands='TAP L 3\nWAIT_SERVICES save 12000 6'
        loaded=play('load'+str(cut),commands,1520-cut,1440-cut)
        assert loaded.count('JS: SURVEY_RESTORED')==1 and slot.read_bytes()==original
        resumed=samples(loaded)
        for t in range((cut//60+1)*60,1501,60):
            assert resumed[t]==run[t],(t,resumed[t],run[t])
    print(folder.name,'three districts, control, round trip and three cold journeys passed',flush=True)
