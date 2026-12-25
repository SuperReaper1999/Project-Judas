"""Check measured positions, bilateral stock, trust and cold continuation."""
import json
import math


def samples(text):
    rows={}
    for line in text.splitlines():
        if not line.startswith('JS: MARKET '):
            continue
        row=json.loads(line[11:])
        p=row['p']
        assert p['tick']==row['tick'] and row['tick'] not in rows
        n=int(p['receipt'] is not None)
        assert row['stock']==[dict(grain=2-p['spent']-n,timber=n),dict(grain=p['relief']+n,timber=2-n)]
        for book in row['books']:
            assert (book['sequence']==3)==bool(n)
            if n:
                record,=book['records']
                assert record['tick']==p['receipt'] and record['kind']=='traded' and .68<record['trust']<.7
        if n:
            for pos,x in zip(row['pos'],[-.7,.7]):
                assert math.hypot(pos['x']-x,pos['y'])<.12
        rows[row['tick']]=row
    return rows


def verify(folder,editor,play):
    base=samples(editor)
    assert editor.count('JS: MARKET_SWAP')==1
    assert base[150]['p']['accepted'] is None and base[180]['actions']==['travel','travel']
    assert base[240]['p']['receipt'] is None and base[240]['pos'][1]['x']>2
    assert abs(base[240]['pos'][0]['x']+.7)<.12 and base[285]['p']['receipt']<=285
    for cut in (120,240,330):
        full=play('save'+str(cut),f'TAP K {cut}\nWAIT_SERVICES save 12000 {cut+3}',460,cut)
        assert full.count('JS: MARKET_SWAP')==1 and samples(full)==base
        slot,=(folder/'data').rglob('market.save')
        original=slot.read_bytes()
        loaded=play('load'+str(cut),'TAP L 3\nWAIT_SERVICES save 12000 6',470-cut,435-cut)
        assert loaded.count('JS: MARKET_RESTORED')==1 and slot.read_bytes()==original
        assert loaded.count('JS: MARKET_SWAP')==int(cut<285)
        resumed=samples(loaded)
        for tick in range(cut+15,451,15):
            assert resumed[tick]==base[tick],(tick,resumed[tick],base[tick])
    for key in ['H','F','T','D']:
        run=play('stop'+key,'TAP '+key+' 210',560,300)
        rows=samples(run)
        assert rows[195]==base[195] and 'JS: MARKET_SWAP' not in run
        end=rows[555]
        assert end['p']['receipt'] is None and end['pos']==rows[240]['pos']
        assert end['p']['spent']==(key=='H') and end['p']['relief']==(key=='F')
        assert end['closed']==(key=='D') and end['books'][1]['sequence']==(2 if key=='T' else 1)
    refused=samples(play('refuse','TAP T 30',330,225))
    assert refused[225]['actions']==['trade','wait'] and refused[330]['p']['accepted'] is None
    run=play('resume','TAP D 210\nTAP D 300',450,375)
    rows=samples(run)
    assert rows[225]['pos']==rows[285]['pos'] and rows[345]['p']['receipt'] is None
    assert rows[405]['p']['receipt']>345 and run.count('JS: MARKET_SWAP')==1
    print(folder.name,'exchange, three cold loads, reserve, relief, trust, expiry and reopening passed',flush=True)
