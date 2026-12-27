"""Three-way geographic ground. Shared CLI and project template with Harbour."""
import argparse
import json
import os
from pathlib import Path
import re
from harbour import CELLS,run,editor,player,records,make,timing


def crossing(data):
    rows=records(data,'HARBOUR')
    assert rows[60][4] and rows[60][6]==3 and rows[60][3]<-11
    assert rows[60][2]<1.1
    assert all(r[8] and r[4] and r[6]==3 and not r[5] for i,r in rows.items() if 60<=i<=420)
    assert any(r[2]>2.2 and abs(r[3])<1 for r in rows.values())
    assert rows[450][3]>4 and rows[600][3]>11 and rows[600][2]<1.1
    assert all(r[4] and r[6]==3 for i,r in rows.items() if 420<i<=600)
    return rows


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build',type=Path)
    parser.add_argument('out',type=Path)
    parser.add_argument('--cell',type=int,choices=range(4),default=0)
    parser.add_argument('--part',choices=['author','editor','export','player','timing'],default='author')
    args=parser.parse_args()
    build,out=args.build.resolve(),args.out.resolve()
    api,size=CELLS[args.cell]
    for k in ('CONFIG','DATA','CACHE','STATE'):
        os.environ[f'XDG_{k}_HOME']=str(out/k.lower())
    project=out/'Review/Harbour.judasproj'
    cell=out/(api+size)
    stage=out/'relocated'
    if args.part=='author':
        make(project.parent,corner=True)
        env=dict(JUDAS_GRAPHICS=api,JUDAS_EDITOR_AUTOTEST=str(out/'edit'),JUDAS_EDITOR_AUTOTEST_COMMANDS='corner')
        if size=='1920x1080':
            env['JUDAS_EDITOR_AUTOTEST_1080']='1'
        data=run(out,'edit',[build/'judas_editor',project],env)
        assert ('renderer=Vulkan' in data)==(api=='vulkan') and '[drawable] '+size in data
        assert 'FAIL' not in data and 'saved three-face corner: PASS' in data,out
        assert 'cancel before first stroke: PASS' in data
        scene=(project.parent/'Scenes/Harbour.judas').read_text()
        d=json.loads(json.loads(re.search(r'planet.surface (".*")',scene)[1]))
        assert d['version']==3 and not d['patches'] and not d['paint']['strokes']
        print('Corner authored',api,size,d['earthworks'].split()[2],flush=True)
    elif args.part=='editor':
        cell.mkdir(exist_ok=True,parents=True)
        (cell/'run.0.walk').touch()
        crossing(editor(build,cell,project,api,size))
    elif args.part=='export':
        run(out,'export',[build/'judas_export','--native',project,out/'full'])
        (out/'full').rename(stage)
    else:
        cell.mkdir(exist_ok=True,parents=True)
        scene=(project.parent/'Scenes/Harbour.judas').read_text()
        digest=json.loads(json.loads(re.search(r'planet.surface (".*")',scene)[1]))['earthworks'].split()[2]
        hidden=out/'hidden'
        project.parent.rename(hidden)
        try:
            route="""FRAMES 657
FRAME_SECONDS 0.016666667
AXIS move_y 1 40 656
ACTION origin_shift 1 110 111"""
            if args.part=='timing':
                crossing(timing(stage,cell,api,size,route+'\nPRESENT_ALL'))
                return
            fresh=crossing(player(stage,cell,api,size,'walk',route+f"""
SCREENSHOT 80 {cell}/ridge.png
SCREENSHOT 275 {cell}/peak.png
ACTION view 1 344 345
SCREENSHOT 370 {cell}/overview.png
SAVE_SLOT test-corner 312
WAIT_SERVICES save 30000 312"""))
            assert fresh[90][7]!=fresh[150][7] and fresh[600][2]<1.1
            assert digest.encode() in next((cell/'data').rglob('test-corner.save')).read_bytes()
            cold=records(player(stage,cell,api,size,'cold',"""FRAMES 344
FRAME_SECONDS 0.016666667
LOAD_SLOT test-corner 2
WAIT_SERVICES save 30000 2
AXIS move_y 1 1 343
ACTION view 1 34 35"""),'HARBOUR')
            for t in range(330,631,30):
                assert fresh[t]==cold[t],(t,fresh[t],cold[t])
            from PIL import Image
            with Image.open(cell/'overview.png') as image:
                hist=image.convert('RGB').getcolors(image.width*image.height)
                assert all(color!=(122,171,207) for _,color in hist)
                count=sum(n for n,(r,g,b) in hist if r>g+5 and g>b+10)
                assert count>image.width*image.height*.01,(cell,count)
            print('Corner crossing and cold descent',api,size,max(r[2] for r in fresh.values()),count,flush=True)
        finally:
            hidden.rename(project.parent)


if __name__=='__main__':
    main()
