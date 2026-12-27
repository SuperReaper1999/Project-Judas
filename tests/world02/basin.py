"""Physical ponds on a rotated planet. Drive the normal Water Brush, Play and cooked game."""
import argparse
import json
import os
from pathlib import Path
import re

from harbour import CELLS,run,editor,player,records,make,timing


def fixture(project):
    make(project.parent)
    source=project.read_text().replace('advanced-fluid-dynamics "false"','advanced-fluid-dynamics "true"')
    keys=json.loads(re.search(r'input-map (.*)',source)[1])
    assert '1 24 ' in keys
    keys=keys.replace('1 24 ','1 25 ',1)+' "pulse" 0 1 "key:F" 1 0'
    project.write_text(re.sub(r'input-map .*',lambda _:'input-map '+json.dumps(keys),source))
    script=project.parent/'Assets/scripts/explorer.js'
    js=script.read_text().replace('Cross the road and swim to the far bank.','Swim to the far bank. F sends a pulse across the middle pond.')
    js=js.replace('  m.velocity=v;',"""  m.velocity=v;
  const centreLake=world.entity('100');
  if(input.pressed('pulse')){
   const hit=add(centreLake.transform.position,mul(up0,2.1));
   const ok=centreLake.gridWater.impulse(hit,mul(right0,3200),1.5);
   console.log('PULSE '+JSON.stringify([s.tick,ok]));
  }
  if(s.tick>=449 && s.tick<=454) {
   const pos=add(centreLake.transform.position,mul(up0,2.1));
   const wave=world.fluidSample(pos,up0,.35,.12,right0);
   console.log('WAVE '+JSON.stringify([s.tick,dot(wave.velocity,right0),length(wave.velocity),centreLake.gridWater.state.pressureIterations]));
  }""")
    js=js.replace("   console.log('HARBOUR '","""   const lake=centreLake.gridWater.state,other=world.entity('101').gridWater.state;
   const probe=world.fluidSample(add(centreLake.transform.position,mul(up0,2.1)),up0,.35,.12,right0);
   console.log('BASIN '+JSON.stringify([s.tick,lake.quantity,lake.storedDisplacement,lake.airMass,
      lake.simulationSuspended,other.quantity,other.simulationSuspended,lake.geometryBakes,
      probe.immersion,dot(probe.velocity,right0),lake.initialQuantity,other.initialQuantity,lake.error,other.error]));
   console.log('HARBOUR '""")
    script.write_text(js)


def swim(data):
    rows=records(data,'HARBOUR')
    lakes=records(data,'BASIN')
    assert any(r[4] and r[6]==3 and r[8] for r in rows.values())
    assert any(not r[4] and r[5]>.45 for r in rows.values()),rows
    for t,l in lakes.items():
        assert l[1]>10 and l[5]>1 and abs(l[1]-l[10])<1e-6 and abs(l[5]-l[11])<1e-6,l
        assert not l[12] and not l[13] and l[7]==1,l
    return rows,lakes


def crossing(frames):
    forward=f"AXIS move_y 1 40 {min(frames-1,1019)}"
    if frames>1020:
        forward+=f"\nAXIS move_y -1 1020 {frames-1}"
    return f"""FRAME_SECONDS 0.016666667
{forward}
AXIS move_x 1 320 362
AXIS move_x -1 475 554
ACTION origin_shift 1 110 111
ACTION pulse 1 450 451"""


def gameplay(game,out,api,size):
    data=player(game,out,api,size,'walk',f"""FRAMES 1761
{crossing(1761)}
SAVE_SLOT test-crossing 516
WAIT_SERVICES save 30000 516
SCREENSHOT 170 {out}/approach.png
SCREENSHOT 395 {out}/shallows.png
SCREENSHOT 530 {out}/swim.png
SCREENSHOT 942 {out}/bank.png
SAVE_SLOT test-away 943
WAIT_SERVICES save 30000 943
SCREENSHOT 1370 {out}/return.png""")
    rows,lakes=swim(data)
    assert 'PULSE [450,true]' in data
    # An accepted request alone does not prove that the internal apertures are open.
    pulse=records(data,'WAVE')
    assert pulse[451][1]>pulse[450][1]+.001 and pulse[451][3]>0,pulse
    cold=player(game,out,api,size,'cold',"""FRAMES 490
FRAME_SECONDS 0.016666667
LOAD_SLOT test-crossing 2
WAIT_SERVICES save 30000 2
AXIS move_y 1 1 489
AXIS move_x -1 1 40""")
    loaded,water=swim(cold)
    for tick in range(540,991,30):
        assert lakes[tick]==water[tick],(tick,lakes[tick],water[tick])
        assert rows[tick]==loaded[tick],(tick,rows[tick],loaded[tick])
    assert rows[510][1]<0<rows[540][1] and all(rows[t][5]>.7 and not rows[t][4] for t in (510,540))
    assert lakes[90][4] and not lakes[540][4] and lakes[930][4] and not lakes[1350][4]
    assert rows[930][4] and rows[930][5]==0 and rows[1350][5]>.45
    assert all(l[6] for t,l in lakes.items() if t>0)
    assert rows[90][7]!=rows[540][7]
    # The load at frame 2 resumes the stored next tick on frame 3.
    returning=player(game,out,api,size,'away',"""FRAMES 814
FRAME_SECONDS 0.016666667
LOAD_SLOT test-away 2
WAIT_SERVICES save 30000 2
AXIS move_y 1 1 78
AXIS move_y -1 79 813""")
    near,restored=swim(returning)
    for tick in range(960,1741,30):
        assert lakes[tick]==restored[tick],(tick,lakes[tick],restored[tick])
        assert rows[tick]==near[tick],(tick,rows[tick],near[tick])
    print('Wet crossing and cold resume',api,size,lakes[540],flush=True)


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
        env=dict(JUDAS_GRAPHICS=api,JUDAS_EDITOR_AUTOTEST=str(out/'edit'),JUDAS_EDITOR_AUTOTEST_COMMANDS='basin')
        if size=='1920x1080':
            env['JUDAS_EDITOR_AUTOTEST_1080']='1'
        data=run(out,'edit',[build/'judas_editor',project],env)
        assert ('renderer=Vulkan' in data)==(api=='vulkan')
        assert 'FAIL' not in data and 'saved physical seam: PASS' in data and '[drawable] '+size in data,out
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
