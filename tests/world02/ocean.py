"""Radial Basic ocean with natural coastlines. Drive the normal Water Brush, Play and cooked game."""
import argparse
import json
import os
from pathlib import Path
import re

from harbour import CELLS,run,editor,player,records,make,timing


def fixture(project):
    make(project.parent)
    path=project.parent/'Scenes/Harbour.judas'
    text=path.read_text().replace(' position 1.6 14 1.6',' position 4 14 4')
    s=json.loads(json.loads(re.search(' planet.surface (.*)',text)[1]))
    s['bands']=[dict(amplitude=3.8,wave=[0,.095,0]),
                dict(amplitude=1.1,wave=[.102,0,-.102])]
    path.write_text(re.sub(' planet.surface .*',lambda _:' planet.surface '+json.dumps(json.dumps(s)),text))
    script=project.parent/'Assets/scripts/explorer.js'
    script.write_text(script.read_text().replace('Cross the road and swim to the far bank.',
        'Follow the beach into the sea. Swim to the next beach.'))


def swim(data):
    rows=records(data,'HARBOUR')
    assert any(r[4] and r[6]==3 and r[8] and r[5]==0 for r in rows.values()),rows
    assert any(not r[4] and r[5]>.45 for r in rows.values()),rows
    return rows


def crossing(frames):
    return f"""FRAME_SECONDS 0.016666667
AXIS move_y 1 40 {frames-1}
AXIS move_x 1 204 242
AXIS move_x -1 428 524
ACTION origin_shift 1 110 111"""


def gameplay(game,out,api,size):
    data=player(game,out,api,size,'walk',f"""FRAMES 1241
{crossing(1241)}
SCREENSHOT 170 {out}/approach.png
SCREENSHOT 346 {out}/shore.png
SCREENSHOT 491 {out}/cross.png
SAVE_SLOT test-coast 600
WAIT_SERVICES save 30000 600
ACTION dive 1 650 690
SCREENSHOT 689 {out}/under.png
SCREENSHOT 1111 {out}/bank.png""")
    rows=swim(data)
    cold=player(game,out,api,size,'cold',"""FRAMES 637
FRAME_SECONDS 0.016666667
LOAD_SLOT test-coast 2
WAIT_SERVICES save 30000 2
AXIS move_y 1 1 636
ACTION dive 1 52 92""")
    restored=swim(cold)
    for t in range(630,1231,30):
        assert rows[t]==restored[t],(t,rows[t],restored[t])
    assert rows[90][7]!=rows[540][7]
    assert rows[450][1]<0<rows[540][1] and all(rows[t][5]>.5 and not rows[t][4] for t in (450,540))
    assert rows[690][5]==1 and rows[1200][4] and rows[1200][5]==0
    print('Radial swim, shore and cold continuation',api,size,rows[540],flush=True)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('build',type=Path)
    p.add_argument('out',type=Path)
    p.add_argument('--cell',type=int,choices=range(4),default=0)
    p.add_argument('--part',choices=['author','editor','export','player','timing'],default='author')
    args=p.parse_args()
    build,out=args.build.resolve(),args.out.resolve()
    for k in ('CONFIG','DATA','CACHE','STATE'):
        os.environ[f'XDG_{k}_HOME']=str(out/k.lower())
    api,size=CELLS[args.cell]
    project=out/'Review/Harbour.judasproj'
    cell=out/(api+size)
    cell.mkdir(exist_ok=True,parents=True)
    if args.part=='author':
        fixture(project)
        env=dict(JUDAS_GRAPHICS=api,JUDAS_EDITOR_AUTOTEST=str(out/'edit'),JUDAS_EDITOR_AUTOTEST_COMMANDS='ocean')
        if size=='1920x1080':
            env['JUDAS_EDITOR_AUTOTEST_1080']='1'
        data=run(out,'edit',[build/'judas_editor',project],env)
        assert ('renderer=Vulkan' in data)==(api=='vulkan')
        assert 'FAIL' not in data and 'saved ocean: PASS' in data and '[drawable] '+size in data,out
    elif args.part=='editor':
        (cell/'run.0.walk').touch()
        swim(editor(build,cell,project,api,size))
    elif args.part=='export':
        run(out,'export',[build/'judas_export','--native',project,out/'full'])
        (out/'full').rename(out/'relocated')
    else:
        hidden=out/'hidden'
        project.parent.rename(hidden)
        try:
            if args.part=='player':
                gameplay(out/'relocated',cell,api,size)
            elif args.part=='timing':
                swim(timing(out/'relocated',cell,api,size,'FRAMES 660\nPRESENT_ALL\n'+crossing(660)))
        finally:
            hidden.rename(project.parent)


if __name__=='__main__':
    main()
