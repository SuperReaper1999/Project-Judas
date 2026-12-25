"""Assert actual movement, addressed reports, changing priorities and resumption."""
import json


def at(text, tick, owner='302'):
    states = [json.loads(line[len('JS: SOCIAL '):]) for line in text.splitlines()
              if line.startswith('JS: SOCIAL ')]
    state, = [s for s in states if s['tick']==tick and s['id']==owner]
    return state


def exchange(text, recipient='302', event=3):
    for speaker in ('301','303'):
        assert text.count('TOLD '+speaker+' '+recipient+' '+str(event))==1
        assert text.count('HEARD '+recipient+' '+speaker+' '+str(event))==1
    assert text.count('JS: TOLD ')==text.count('JS: HEARD ')==2
    other = '304' if recipient=='302' else '302'
    assert not at(text,120,other)['reports'] and at(text,120,other)['choice']=='wait'
    assert at(text,120,recipient)['reports']==[{'sender':'301','claim':1},{'sender':'303','claim':-1}]


def verify(folder, editor, play):
    exchange(editor)
    assert at(editor,120)['position']['x']<-5
    saved = play('default','TAP K 60\nWAIT_SERVICES save 12000 63')
    exchange(saved)
    assert len(at(saved,60)['reports'])==1
    assert at(saved,120)['score']>.5 and at(saved,120)['choice']=='approach'
    slot, = (folder/'data').rglob('conversation.save')
    original = slot.read_bytes()
    resume = play('resume','TAP L 3\nWAIT_SERVICES save 12000 6')
    assert resume.count('JS: RESUMED ')==4 and 'JS: OBSERVED' not in resume
    assert resume.count('JS: TOLD ')==1 and 'TOLD 303 302 3' in resume
    assert resume.count('JS: HEARD ')==1 and 'HEARD 302 303 3' in resume
    assert at(resume,120)==at(saved,120)
    assert slot.read_bytes()==original

    changed = play('reverse','TAP H 65')
    exchange(changed)
    assert at(changed,60)==at(saved,60)
    assert at(changed,120)['score']<-.5 and at(changed,120)['choice']=='leave'
    assert at(changed,120)['position']['x']>at(changed,90)['position']['x']+.7
    tie = play('tie','TAP H 65\nTAP H 85')
    exchange(tie)
    assert at(tie,120)['score']==0 and at(tie,120)['choice']=='wait'
    assert at(tie,120)['position']==at(tie,135)['position']
    alternate = play('friend','TAP T 5')
    exchange(alternate,'304',4)
    assert at(alternate,120,'304')['choice']=='approach'
    assert at(alternate,120,'304')['position']['y']>-3
    removed = play('removed','TAP D 60')
    assert removed.count('JS: TOLD ')==1 and at(removed,120)['choice']=='wait'
    assert at(removed,120)['position']==at(removed,135)['position']
    print(folder.name,'conversation, recipient change, trust, tie, removal and cold continuation passed',flush=True)
