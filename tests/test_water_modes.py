"""Exercise Water Brush mode changes through native Play and relocated exports."""
from pathlib import Path
import json
import math
import os
import re
import shutil
import subprocess
import sys
from test_lake_editor import ROOT, prepare


def probes(log, mode):
    rows = [json.loads(x) for x in re.findall(r'BRUSH (\[[^\n]+?\])', log)]
    assert rows and rows[0][0] == 15, log[-600:]
    grid = mode in ('advanced', 'both')
    for tick, count, wet, dry, other, quantity, balance, paused, added, removed in rows:
        assert count == int(grid) and wet > .5 and dry == 0, rows
        assert other == int(mode == 'both'), rows
        assert not paused and abs(balance) < .0001 and (quantity > 0) == grid, rows
    return rows


def main(build, run):
    run.mkdir()
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', JUDAS_ENGINE_ROOT=str(ROOT),
               XDG_DATA_HOME=str(run/'data'), XDG_CONFIG_HOME=str(run/'config'),
               XDG_CACHE_HOME=str(run/'cache'), XDG_STATE_HOME=str(run/'state'))
    project = run/'game/basic_water_lab.judasproj'
    scene = run/'game/Scenes/stillwater.judas'

    def launch(name, args, **extra):
        log, err = run/(name+'.log'), run/(name+'.stderr')
        with log.open('w') as out, err.open('w') as diagnostics:
            p = subprocess.Popen(args, env=dict(env, **extra), cwd=ROOT, stdout=out, stderr=diagnostics)
            _, code, usage = os.wait4(p.pid, 0)
            p.returncode = os.waitstatus_to_exitcode(code)
            assert not code, (name, err.read_text()[-900:])
        return log.read_text()+'\n'+err.read_text(), usage.ru_maxrss

    def editor(action, play=False):
        name = ('play-' if play else '')+action
        (run/(name+'.0.water-mode')).write_text('check' if play else action)
        if play:
            for suffix in ['0.play','0.resident','0.capture','1.quit']:
                (run/(name+'.'+suffix)).touch()
        text, _ = launch(name,[build/'judas_editor',project],JUDAS_EDITOR_AUTOTEST=str(run/name),
                         JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1')
        assert '[water mode]' in text and ' PASS' in text, text[-600:]
        if play:
            assert 'finished 0' in text and 'diagnostics=0' in text, text[-600:]
            print(name,probes(text, action)[-1])
        else:
            shutil.copyfile(run/(name+'.0.saved.judas'),scene)
            print(name, 'saved')

    prepare(run, coast=True)
    project.write_text(project.read_text().replace('advanced-fluid-dynamics "false"',
                                                   'advanced-fluid-dynamics "true"'))
    player=run/'game/Assets/scripts/player.js'
    text=player.read_text().replace('STILLWATER / BASIC WATER','WATER BRUSH / COAST')
    text=text.replace('Basic water / no particle or flow components authored','Water Brush comparison')
    start=text.index('  if(this.tick===60)')
    end=text.index('  if(water.immersion>0)',start)
    text=text[:start]+"""  if(this.tick===170 && world.gridWaterRegions.length){
   const sea=world.gridWaterRegions[0].gridWater;
   console.log("DRAIN "+sea.changeVolume({x:1,y:-1,z:-31},-.25,.8));
  }
  if(this.tick%15===0){
   const grids=world.gridWaterRegions;
   const wet=world.fluidSample({x:2,y:-1,z:-6},up,.1,.2,right);
   const dry=world.fluidSample({x:2,y:-1,z:12},up,.1,.2,right);
   const other=world.fluidSample({x:38,y:-1,z:-12},up,.1,.2,right);
   const s=grids.length?grids[0].gridWater.state:null;
   console.log("BRUSH "+JSON.stringify([this.tick,grids.length,wet.immersion,dry.immersion,other.immersion,
     s?s.quantity:0,s?s.quantity-s.initialQuantity-s.addedQuantity+s.removedQuantity:0,
     s?s.paused:false,s?s.addedQuantity:0,s?s.removedQuantity:0]));
  }
"""+text[end:]
    player.write_text(text.replace('this.tick>465','this.tick>165').replace('x:0,y:53,z:0','x:5,y:57,z:0'))
    for action in ('basic','advanced','back'):
        editor(action)
    for mode in ('advanced','basic','back','both'):
        snapshot=run/('advanced.0.both.judas' if mode=='both' else mode+'.0.saved.judas')
        shutil.copyfile(snapshot,scene)
        if mode!='both':
            editor(mode,True)
        launch('export-'+mode,[build/'judas_export','--native',project,run/'cooked'])
        moved=run/('relocated-'+mode)
        (run/'cooked').rename(moved)
        (run/'game').rename(run/'away')
        try:
            for api in ('opengl','vulkan'):
                for height in (720,1080):
                    name=f'{mode}-{api}-{height}'
                    width=height*16//9
                    route=run/(name+'.txt')
                    route.write_text(f'FRAMES 191\nENTITY 64\nFRAME_SECONDS 0.016666667\nPRESENT_ALL\n'
                                     f'EXPECT_VIEWPORT {width} {height} 30\nSCREENSHOT 180 {run}/{name}.png\n')
                    text,rss=launch(name,[moved/'judas'],JUDAS_TEST_SCRIPT=str(route),
                                    JUDAS_WINDOW_SIZE=f'{width}x{height}',JUDAS_GRAPHICS=api)
                    samples=probes(text,mode)
                    assert samples[-1][0]>=180 and 'Grid water paused' not in text
                    if mode in ('advanced','both'):
                        assert 'DRAIN -0.25' in text and samples[-1][-1]>=.25 and samples[-1][-2]>0.0001, samples[-1]
                    rows=[dict(re.findall(r'(\w+)=([^\s]+)',line)) for line in text.splitlines() if '[HarnessPresent]' in line]
                    intervals=sorted(float(x['intervalMs']) for x in rows if 30<=int(x['frame'])<165)
                    assert len(intervals)==135 and all(x['discarded']=='0' for x in rows)
                    print(name,[round(intervals[math.ceil(q*len(intervals))-1],3) for q in (.5,.95,.99,1)],
                          'KiB',rss,'last',samples[-1])
        finally:
            (run/'away').rename(run/'game')
    shutil.copyfile(run/'advanced.0.saved.judas',scene)


if __name__=='__main__':
    main(*(Path(p).resolve() for p in sys.argv[1:]))
