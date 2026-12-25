"""Run from the repo root via workspace_storage.py run with a fresh output path."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('build',type=Path)
parser.add_argument('out',type=Path)
variant = parser.add_mutually_exclusive_group()
variant.add_argument('--witness',action='store_true')
variant.add_argument('--social',action='store_true')
variant.add_argument('--reputation',action='store_true')
variant.add_argument('--commitments',action='store_true')
variant.add_argument('--routines',action='store_true')
variant.add_argument('--cooperation',action='store_true')
variant.add_argument('--commons',action='store_true')
variant.add_argument('--harvest',action='store_true')
variant.add_argument('--barter',action='store_true')
variant.add_argument('--settlement',action='store_true')
variant.add_argument('--population',action='store_true')
args = parser.parse_args()
build, out = args.build.resolve(),args.out.resolve()
out.mkdir(parents=True)
here = Path(__file__).resolve().parent
verify = None
if args.population:
    from population.verify import verify
    here = here/'population'
elif args.settlement:
    from settlement.verify import verify
    here = here/'settlement'
elif args.barter:
    from barter.verify import verify
    here = here/'barter'
elif args.harvest:
    from harvest.verify import verify
    here = here/'harvest'
elif args.commons:
    from commons.verify import verify
    here = here/'commons'
elif args.cooperation:
    from cooperation.verify import verify
    here = here/'cooperation'
elif args.routines:
    from routines.verify import verify
    here = here/'routines'
elif args.commitments:
    from commitments.verify import verify
    here = here/'commitments'
elif args.reputation:
    from reputation.verify import verify
    here = here/'reputation'
elif args.social:
    from social.verify import verify
    here = here/'social'
elif args.witness:
    from witness.verify import verify
    here = here/'witness'
subprocess.run([sys.executable,'-B',here/'prepare.py',out/'workshop'],check=True)
project = out/'workshop/Community.judasproj'
game = out/'relocated game'

def run(folder, name, command, **extra):
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', XDG_DATA_HOME=str(folder/'data'),
               XDG_CONFIG_HOME=str(out/'config'), XDG_CACHE_HOME=str(out/'cache'), **extra)
    log = folder/(name+'.log')
    err = folder/(name+'.stderr')
    with log.open('w') as stdout, err.open('w') as stderr:
        subprocess.run(command, cwd=folder, env=env, stdout=stdout, stderr=stderr,
                       check=True, timeout=180)
    text = log.read_text()
    diagnostics = err.read_text()
    for fault in ['Script exception','script fault','TypeError:', 'ReferenceError:', 'SyntaxError:']:
        assert fault not in text+diagnostics, (log,fault)
    rows = [json.loads(s[14:]) for s in text.splitlines() if s.startswith('JS: COMMUNITY ')]
    for row in rows:
        assert row['books'][1]['records']==[] and row['positions'][1]==7, log
    return rows,text,diagnostics

run(out,'export',[build/'judas_export',project,out/'package'])
(out/'package').rename(game)
for api in ('opengl','vulkan'):
    for size in ('1280x720','1920x1080'):
        folder = out/(api+size)
        folder.mkdir()
        prefix = folder/'play'
        for suffix in ('0.resident','0.drive','0.play','1.quit'):
            Path(f'{prefix}.{suffix}').touch()
        edit = dict(JUDAS_GRAPHICS=api,JUDAS_EDITOR_AUTOTEST=str(prefix),
                    JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1')
        if size=='1920x1080':
            edit['JUDAS_EDITOR_AUTOTEST_1080']='1'
        rows,editor,err = run(folder,'editor',[build/'judas_editor',project],**edit)
        assert 'diagnostics=0' in err and 'toolbar Stop activated: PASS' in err and 'finished 0' in err

        def play(name, commands, frames=150, capture=120):
            route = folder/(name+'.txt')
            route.write_text(f'FRAMES {frames}\nFRAME_SECONDS 0.016666667\n'+commands+
                             f'\nSCREENSHOT {capture} {folder}/{name}.png\n')
            result = run(folder,name,[game/'judas',game/'game.judasproj'],
                         JUDAS_ENGINE_ROOT=str(game/'engine'), JUDAS_GRAPHICS=api,
                         JUDAS_WINDOW_SIZE=size,JUDAS_TEST_SCRIPT=str(route))
            if verify is not None:
                return result[1]
            assert len(result[0])>=4 and result[0][0]['decisions']==['assist','wait'], route
            return result

        if verify is not None:
            verify(folder,editor,play)
            continue
        assert len(rows)>=12 and rows[0]['decisions']==['assist','wait'] and rows[-1]['positions'][0]<-8
        saved,_,_ = play('save','TAP H 10\nTAP K 65\nWAIT_SERVICES save 12000 68')
        record = saved[1]['books'][0]['records']
        assert record[0]['kind']=='supplies' and .89<record[0]['trust']<.91
        assert saved[-1]['positions'][0]<-8
        slot, = (folder/'data').rglob('community.save')
        original = slot.read_bytes()
        for action in ('D','C'):
            rows,text,_ = play(action,'TAP L 3\nWAIT_SERVICES save 12000 6\nTAP F 35\nTAP '+action+' 65\nTAP F 95')
            assert text.count('COMMUNITY_RESTORED')==1 and text.count('REDELIVERY false')==2
            assert rows[0]['books'][0]['tick']>65 and rows[0]['positions'][0]<-7.5
            assert rows[1]['books'][0]['records']==record
            last = rows[-1]
            assert last['decisions']==['wait','wait'] and last['present']==(action=='C')
            remaining = last['books'][0]['records']
            if action=='C':
                assert [r['target'] for r in remaining]==['102','103']
            else:
                assert remaining==record
            assert slot.read_bytes()==original
        print(folder.name,'editor, movement, cold restore, replay, removal and eviction passed',flush=True)
