"""Compare ballots and actual store collection across independent game processes."""
import json


def samples(text):
    prefix = 'JS: STORE '
    rows = {}
    for line in text.splitlines():
        if not line.startswith(prefix):
            continue
        row = json.loads(line[len(prefix):])
        assert row['tick'] not in rows
        rows[row['tick']] = row
        p = row['poll']
        if p:
            assert p['stock']+p['received']==1
            assert p['received']==int(p['status']=='delivered')
            if p['received']:
                assert abs(row['pos']['y']-3)<.12 and row['pos']['x']==-9
    return rows


def verify(folder,editor,play):
    base=samples(editor)
    assert editor.count('JS: STORE_TRANSFER')==1
    assert len(base[195]['poll']['votes'])==1
    assert [v['share'] for v in base[255]['poll']['votes']]==[True,False,True]
    assert base[300]['actions'][3]=='collect' and -3<base[300]['pos']['y']<3
    assert base[300]['poll']['stock']==1 and base[360]['poll']['received']==1
    for cut in (195,300,390):
        full=play('save'+str(cut),f'TAP K {cut}\nWAIT_SERVICES save 12000 {cut+3}',460,cut)
        assert full.count('JS: STORE_TRANSFER')==1 and samples(full)==base
        slot,=(folder/'data').rglob('commons.save')
        original=slot.read_bytes()
        loaded=play('load'+str(cut),'TAP L 3\nWAIT_SERVICES save 12000 6',470-cut,435-cut)
        assert loaded.count('JS: STORE_RESTORED')==1 and slot.read_bytes()==original
        assert loaded.count('JS: STORE_TRANSFER')==int(cut<360)
        resumed=samples(loaded)
        for tick in range(cut+15,451,15):
            assert resumed[tick]==base[tick],(tick,resumed[tick],base[tick])
    for key,expected in [('C',[True,False]),('H',[True,False,False]),('T',[True,False,False])]:
        run=play('vote'+key,'TAP '+key+' 15',380,330)
        row=samples(run)[375]
        assert [v['share'] for v in row['poll']['votes']]==expected,row
        assert row['poll']['status']=='retained' and row['pos']['y']==-3
        assert 'JS: STORE_TRANSFER' not in run
    run=play('closed','TAP D 300',560,540)
    rows=samples(run)
    assert rows[540]['poll']['status']=='expired' and 'JS: STORE_TRANSFER' not in run
    assert rows[330]['pos']==rows[540]['pos'] and -3<rows[330]['pos']['y']<3
    print(folder.name,'vote, handover, three cold loads, tie, hunger, trust and expiry passed',flush=True)
