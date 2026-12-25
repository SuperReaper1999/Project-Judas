"""Compare complete decision, memory, ownership and position samples across processes."""
import json


def at(text,tick):
    prefix='JS: PROMISE '
    rows=[json.loads(line[len(prefix):]) for line in text.splitlines() if line.startswith(prefix)]
    row,=[r for r in rows if r['plan']['tick']==tick]
    return row


def outcome(text,tick,status):
    assert text.count('JS: OUTCOME ')==1 and 'JS: OUTCOME '+status in text
    row=at(text,tick)
    goal=row['plan']['goals'][0]
    assert goal['status']==status
    if status=='impossible':
        assert row['book']['sequence']==0 and not row['book']['records']
        assert row['reaction']=='wait' and row['parcel']=='301'
        return
    kept=status=='fulfilled'
    assert row['reaction']==('thank' if kept else 'decline')
    assert row['parcel']==('302' if kept else '301')
    assert goal['ended']<360 if kept else goal['ended']==360
    assert row['book']['sequence']==1
    assert row['book']['records']==[dict(sequence=1,target='301',tick=goal['ended'],
                                        kind='kept' if kept else 'missed',trust=.6 if kept else -.4)]


def verify(folder,editor,play):
    outcome(editor,420,'fulfilled')
    assert at(editor,420)['plan']['goals'][1]['status']=='fulfilled'
    load='TAP L 3\nWAIT_SERVICES save 12000 6'
    for name,commands,cut in [('interrupt','TAP T 135',150),('kept','',300),('broken','TAP H 135',375)]:
        run=play(name,commands+f'\nTAP K {cut}\nWAIT_SERVICES save 12000 {cut+3}',465,420)
        outcome(run,420,'expired' if name=='broken' else 'fulfilled')
        assert at(run,135)['parcel']=='301'
        if name=='interrupt':
            paused=at(run,150)
            assert paused['choice']=='rest-01' and paused['parcel']=='301'
            assert 0<paused['plan']['goals'][1]['progress']<45
            assert at(run,210)['choice']=='meal-01'
        slot,=(folder/'data').rglob('promises.save')
        original=slot.read_bytes()
        resumed=play(name+'-load',load,465-cut,435-cut)
        assert resumed.count('JS: PROMISE_RESTORED')==1 and slot.read_bytes()==original
        assert resumed.count('JS: OUTCOME ')==(1 if name=='interrupt' else 0)
        for t in range(cut+15,451,15):
            assert at(run,t)==at(resumed,t),(name,t,at(run,t),at(resumed,t))
    outcome(play('missing','TAP D 135',390,210),375,'impossible')
    print(folder.name,'interruption, fulfilment, expiry, missing destination and cold loads passed',flush=True)
