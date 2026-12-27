"""Author and qualify a bounded, pump-free downhill release in the river workshop."""
import argparse
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess

ROOT=Path(__file__).resolve().parents[2]
HERE=Path(__file__).resolve().parent
ID='252c980455e4d98bdd9180c9a3d90ebc'


def once(text,old,new):
    if text.count(old)!=1:raise RuntimeError('River fixture changed: '+old)
    return text.replace(old,new,1)


def prepare(build,out,kind):
    project=out/'project'
    shutil.copytree(ROOT/'projects/terrain_river_demo',project,
                    ignore=shutil.ignore_patterns('Saves','.judas','.cache','build','README.md'))
    # SaveService derives the slot namespace from the project name and
    # filename. Keep all three controls separate from the original workshop.
    title={'release':'Finite Downhill Release','zero':'Downhill Control - Zero Gravity',
           'dry':'Downhill Control - Dry'}[kind]
    config=project/'terrain_river_demo.judasproj'
    config.write_text(once(config.read_text(),'name "Finite River Lab"',f'name "{title}"'))
    source=project/'Authoring'/('lake-'+ID+'.judasterrain2');terrain=json.loads(source.read_text())
    nx,spacing=terrain['samplesX'],terrain['spacing']
    # A surveyed 1:10 plane added to the existing river-bed shape. The whole
    # water grid stays upright; source assets, not visual vertices, own it.
    terrain['heights']=[value+.4-.1*((i%nx-(nx-1)/2)*spacing) for i,value in enumerate(terrain['heights'])]
    source.write_text(json.dumps(terrain,separators=(',',':'))+'\n')
    asset=project/'Assets/Terrain'/ID/('lake-'+ID+'.judasterrain')
    with (out/'pack.log').open('w') as log:
        subprocess.run([build/'judas_terrain_author','v2-pack',source,asset],check=True,stdout=log,stderr=subprocess.STDOUT,timeout=120)
    scene=project/'Scenes/river.judas';text=scene.read_text()
    text=once(text,'name "Finite River Lab"',f'name "{title}"')
    text=once(text,'fluid-volume.fill-height 1.2','fluid-volume.fill-height '+('0' if kind=='dry' else '1.5'))
    text=once(text,'fluid-volume.shore -1 0 0 3.3333335 0 6.666667 0 10 0 10 4 6.666667 4 3.3333335 4 0 4',
              'fluid-volume.shore -1 0 0 3.2 0 3.2 4 0 4')
    text=once(text,'position -1.8 1.3 0','position 2 0.8 0')
    if kind=='zero':text=once(text,'gravity uniform 9.81','gravity uniform 0')
    # Inlet/outlet signs describe the original pumped sample and would mislabel this release.
    for ident in (5,6):
        text,count=re.subn(r'^object '+str(ident)+r' .*?^end\n','',text,flags=re.M|re.S)
        if count!=1:raise RuntimeError('missing original sign')
    scene.write_text(text)
    script=(HERE/'release.js').read_text()
    if kind!='release':
        script=once(script,'FINITE DOWNHILL RELEASE / WATCH',title.upper())
        script=once(script,'Initial upstream water only. Gravity moves it downhill.',
                    'Gravity off. Watch the dry downstream reach.' if kind=='zero'
                    else 'Gravity on. No water in this control.')
    (project/'Assets/scripts/river.js').write_text(script)
    return config


def rows(log,key):
    prefix='JS: '+key+' '
    return [json.loads(s[len(prefix):]) for s in log.read_text().splitlines() if s.startswith(prefix)]


def distance(a,b):return math.sqrt(sum((a[k]-b[k])**2 for k in 'xyz'))


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build',type=lambda x:Path(x).resolve());parser.add_argument('output',type=lambda x:Path(x).resolve())
    parser.add_argument('--size',choices=('1280x720','1920x1080'),default='1280x720')
    parser.add_argument('--graphics',choices=('opengl','vulkan'),default='opengl')
    args=parser.parse_args();args.output.mkdir(parents=True)
    allrows={};project_paths={}
    for kind in ('release','zero','dry'):
        folder=args.output/kind;folder.mkdir();project=prepare(args.build,folder,kind);project_paths[kind]=str(project)
        env=dict(os.environ,SDL_AUDIODRIVER='dummy',JUDAS_ENGINE_ROOT=str(ROOT),JUDAS_GRAPHICS=args.graphics,JUDAS_WINDOW_SIZE=args.size,
                 XDG_DATA_HOME=str(folder/'data'),XDG_CONFIG_HOME=str(folder/'config'),XDG_CACHE_HOME=str(folder/'cache'),XDG_STATE_HOME=str(folder/'state'))
        for cold in ((False,True) if kind=='release' else (False,)):
            mode='cold' if cold else 'fresh';route=folder/(mode+'.route')
            command='LOAD_SLOT test-downhill 2\nWAIT_SERVICES save 30000 2\n' if cold else ('SAVE_SLOT test-downhill 100\nWAIT_SERVICES save 30000 110\n' if kind=='release' else '')
            route.write_text(f'FRAMES {510 if cold else 601}\nFRAME_SECONDS 0.016666667\n'+command+
                             'EXPECT_VIEWPORT '+args.size.replace('x',' ')+' 30\n')
            log=folder/(mode+'.log')
            with log.open('w') as stream:
                subprocess.run([args.build/'judas',project],cwd=ROOT,env=dict(env,JUDAS_TEST_SCRIPT=str(route)),
                               stdout=stream,stderr=subprocess.STDOUT,check=True,timeout=180)
            marker='created Vulkan device' if args.graphics=='vulkan' else 'created OpenGL'
            assert '[Graphics] '+marker in log.read_text(), (log,args.graphics)
            if cold:
                restore=rows(log,'RESTORE');assert len(restore)==1 and 95<=restore[0][0]<150,log
            else:
                grade,=rows(log,'GRADE');assert all(abs(a-b)<1e-4 for a,b in zip(grade,[.7,.5,.3,.1])),log
            data=rows(log,'RELEASE');assert len(data)>=45,log
            if cold:data=[r for r in data if r[0]>=restore[0][0]]
            allrows[kind+'_'+mode]={r[0]:r for r in data}
            print(kind,mode,'samples',len(data),'ticks',data[0][0],data[-1][0],flush=True)
    water=allrows['release_fresh'];zero=allrows['zero_fresh'];dry=allrows['dry_fresh'];cold=allrows['release_cold']
    assert water[0][1]>4 and zero[0][1]==water[0][1] and dry[0][1]==0
    # Receiving stations must start dry; require real occupancy, in downstream order.
    points=(-1,0,1,2,3);arrival=[]
    for i in range(1,6):
        assert water[0][8][i]['immersion']==0 and zero[0][8][i]['immersion']==0
        hits=[r for r in water.values() if r[8][i]['immersion']>.1]
        assert hits and hits[0][8][i]['velocity']['x']>.05
        assert all(r[8][i]['immersion']==0 for r in zero.values())
        arrival.append(hits[0][0])
    assert all(a<b for a,b in zip(arrival,arrival[1:])),arrival
    # Compare the physical float against the same gravitational fall without water.
    assert water[0][9]['immersion']==0 and dry[0][9]['immersion']==0
    immersed=max(r[9]['immersion'] for r in water.values());dry_immersed=max(r[9]['immersion'] for r in dry.values())
    body_delta=distance(water[600][5],dry[600][5]);assert immersed>.1 and dry_immersed==0 and body_delta>.4
    assert all(distance(r[5],zero[0][5])<1e-6 for r in zero.values())
    # Every fixed step is checked in release.js; here also inspect the sampled
    # receipts/air and compare restored fluid and real dynamic-body snapshots.
    initial,air=water[0][1:3]
    for data in (water,zero):
        assert all(abs(r[1]-initial)<1e-6 and abs(r[2]-air)<1e-5 and r[3]==0 and r[4]==0 for r in data.values())
    assert all(r[1]==0 and r[3]==0 and r[4]==0 for r in dry.values())
    common=sorted(set(water)&set(cold));assert len(common)>30
    for t in common:
        a,b=water[t],cold[t]
        assert abs(a[1]-b[1])<1e-6 and abs(a[2]-b[2])<1e-5 and a[3:5]==b[3:5]
    # fixedUpdate samples immediately before the solve. The first pair is the
    # restored checkpoint, the next pair is the first completed resumed step.
    assert common[:2]==[restore[0][0],restore[0][0]+1],common[:2]
    first=common[1]
    first_position_delta=distance(water[common[0]][5],cold[common[0]][5])
    assert first_position_delta<.001
    pos_delta=max(distance(water[t][5],cold[t][5]) for t in common)
    velocity_delta=max(distance(water[t][6],cold[t][6]) for t in common)
    spin_delta=max(distance(water[t][7],cold[t][7]) for t in common)
    fluid_delta=max(abs(x['immersion']-y['immersion']) for t in common for x,y in zip(water[t][8],cold[t][8]))
    body_immersion=max(abs(water[t][9]['immersion']-cold[t][9]['immersion']) for t in common)
    assert max(pos_delta,velocity_delta,spin_delta,fluid_delta,body_immersion)<1e-6,(
        pos_delta,velocity_delta,spin_delta,fluid_delta,body_immersion)
    for i in (4,5):
        assert next(t for t in common if water[t][8][i]['immersion']>.1)==next(t for t in common if cold[t][8][i]['immersion']>.1)
    assert max(r[9]['immersion'] for r in cold.values())>.1 and distance(cold[600][5],dry[600][5])>.4
    summary={'graphics':args.graphics,'size':args.size,'grade_ray_heights_m':[.7,.5,.3,.1], 'initial_m3':initial, 'air_ledger':air,
             'stations_x_m':points, 'first_immersion_over_0.1_ticks':arrival,
             'float_max_immersion':immersed,'float_vs_dry_distance_m_at_600':body_delta,
             'receipts_added_removed_m3':[0,0],'cold_matched_samples':len(common),
             'no_gravity_receivers_remained_dry':True,'cold_first_position_difference_m':first_position_delta,
             'first_resumed_tick':first,'first_step_position_error_m':distance(water[first][5],cold[first][5]),
             'cold_max_body_immersion_difference':body_immersion,'cold_max_position_difference_m':pos_delta,
             'cold_max_linear_velocity_difference_m_s':velocity_delta,'cold_max_angular_velocity_difference_rad_s':spin_delta,
             'cold_max_probe_immersion_difference':fluid_delta,'projects':project_paths}
    (args.output/'results.json').write_text(json.dumps(summary,indent=2)+'\n');print(json.dumps(summary,indent=2),flush=True)


if __name__=='__main__':main()
