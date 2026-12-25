"""Verify reputation through actual Utility decisions, movement and cold load."""
import json
from social.verify import at


def facts(text, tick, owner='302'):
    prefix = 'JS: REPUTATION '
    rows = [json.loads(line[len(prefix):]) for line in text.splitlines() if line.startswith(prefix)]
    row, = [r for r in rows if r['owner']==owner and r['tick']==tick]
    return row


def closed(text):
    assert text.count('JS: VERIFIED ')==1
    initial, next_time = at(text,120), at(text,420)
    assert len(initial['reports'])==2 and initial['reports']==next_time['reports']
    assert initial['drive']==3 and next_time['drive']==4
    assert initial['choice']=='approach' and initial['position']['x']<-5
    assert at(text,195)['choice']=='leave' and at(text,300)['position']['x']>-3.5
    assert next_time['score']<-.5 and next_time['choice']=='leave'
    before, after = facts(text,120), facts(text,195)
    assert before['receipt'] is None and before['sequence']==2
    assert after['receipt']['result']==-1 and after['receipt']['sequence']==3
    assert after['sequence']==4 and after['records']==facts(text,420)['records']
    assert [r['kind'] for r in after['records']]==['contradicted','confirmed']
    assert facts(text,420,'304')['records']==before['records'] and not at(text,420,'304')['reports']


def verify(folder, editor, play):
    closed(editor)
    load = 'TAP L 3\nWAIT_SERVICES save 12000 6'
    for tick in (120,195):
        run = play(f'save{tick}',f'TAP K {tick}\nWAIT_SERVICES save 12000 {tick+3}',445,420)
        closed(run)
        slot, = (folder/'data').rglob('reputation.save')
        original = slot.read_bytes()
        resumed = play(f'load{tick}',load,450-tick,425-tick)
        assert resumed.count('JS: RESUMED ')==4
        assert resumed.count('JS: VERIFIED ')==(1 if tick==120 else 0)
        assert resumed.count('JS: TOLD ')==2
        for t in (240,300,420):
            assert facts(resumed,t)==facts(run,t)
            assert at(resumed,t)==at(run,t)
        assert slot.read_bytes()==original
    opened = play('open','TAP F 5',310,280)
    assert opened.count('JS: VERIFIED ')==1
    positive = facts(opened,285)
    assert positive['receipt']['result']==1 and positive['sequence']==4
    assert [r['kind'] for r in positive['records']]==['confirmed','contradicted']
    assert at(opened,285)['choice']=='approach' and at(opened,285)['position']['x']<-8
    missing = play('missing','TAP D 120',275,240)
    assert 'JS: VERIFIED ' not in missing and at(missing,240)['choice']=='wait'
    assert facts(missing,240)['records']==facts(missing,120)['records']
    print(folder.name,'closed, learned decision, pre/post cold continuation, open and missing passed',flush=True)
