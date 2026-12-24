"""Assert decisions, physical movement and actual addressed native signals."""
import json


def events(text, name):
    prefix = 'JS: '+name+' '
    return [json.loads(s[len(prefix):]) for s in text.splitlines() if s.startswith(prefix)]


def snapshot(text, tick, choices):
    rows = [r for r in events(text,'RESIDENT') if r['book']['tick']==tick]
    rows.sort(key=lambda r:r['book']['owner'])
    assert [r['book']['owner'] for r in rows]==['301','302','303'], rows
    assert [r['choice'] for r in rows]==choices, rows
    assert all(len(r['book']['records'])<=2 for r in rows)
    return rows


def sight(text, clear):
    hits = sorted(events(text,'SIGHT'), key=lambda r:r['id'])
    assert [r['id'] for r in hits]==['301','302','303']
    assert all(not r['stale'] for r in hits)
    assert [r['distance'] for r in hits]==[3,None,4]
    assert [r['visible'] for r in hits]==[True,None,clear]
    assert [r['seen'] for r in hits]==[True,False,clear]
    assert hits[0]['rays'] and hits[2]['rays']


def verify(folder, editor, play):
    initial = ['assist','wait','wait']
    informed = ['assist','investigate','wait']
    sight(editor,False)
    start = snapshot(editor,120,initial)
    assert start[0]['position']['y']>2 and start[1]['position']['x']==7
    assert not start[1]['book']['records'] and not start[2]['book']['records']
    clear = play('clear','TAP T 4')
    sight(clear,True)
    snapshot(clear,120,['assist','wait','assist'])
    saved = play('share','TAP H 65\nTAP H 85\nTAP K 105\nWAIT_SERVICES save 12000 109')
    sight(saved,False)
    snapshot(saved,60,initial)
    assert saved.count('RECEIPT 302 true')==1 and saved.count('RECEIPT 302 false')==1
    assert saved.count('RECEIPT 301 false')==1
    rows = snapshot(saved,90,informed)
    assert rows[1]['position']['x']>7.2
    records = [r['book']['records'] for r in rows]
    assert not records[2]
    for i in [0,1]:
        assert records[i]==[dict(target='101',kind='foodDrive',sequence=1,tick=30,
                                 trust=.8/(i+1),source='301',witness='301',confidence=1/(i+1))]
    slot, = (folder/'data').rglob('witness.save')
    original = slot.read_bytes()
    for action in ('D','C'):
        text = play(action,'TAP L 3\nWAIT_SERVICES save 12000 6\nTAP H 25\nTAP '+action+' 62\nTAP H 95')
        assert all(text.count('RESTORED '+i)==1 for i in ['301','302','303'])
        assert not events(text,'SIGHT') and 'RECEIPT 302 true' not in text
        assert text.count('RECEIPT 302 false')==(2 if action=='C' else 1)
        restored = snapshot(text,150,informed)
        assert [r['book']['records'] for r in restored]==records
        last = snapshot(text,210,initial if action=='C' else ['wait']*3)
        assert all(r['present']==(action=='C') for r in last)
        assert last[0]['book']['records']==records[0] and not last[2]['book']['records']
        if action=='C':
            assert [r['target'] for r in last[1]['book']['records']]==['102','103']
        else:
            assert last[1]['book']['records']==records[1]
        assert slot.read_bytes()==original
    print(folder.name,'sight, wall control, selective share, loop, cold restore, removal and eviction passed',flush=True)
