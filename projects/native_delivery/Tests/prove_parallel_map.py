"""Development workload for exported, pure numeric map dispatch in fixedUpdate."""
import json
import os
import statistics
from pathlib import Path
import re
import shutil
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace

import compiled_replay as replay
from compiled_matrix import REPO, digest
from player_trace import require, rows
from prove_browser import play, probes


def select(mode, velocity):
    if velocity and mode == '0':
        os.environ['JUDAS_DISABLE_VELOCITY_BATCH'] = '1'
    else:
        os.environ.pop('JUDAS_DISABLE_VELOCITY_BATCH', None)
    if mode == 'b':
        os.environ['JUDAS_DISABLE_POSITION_BATCH'] = '1'
        mode = '0'
    else:
        os.environ.pop('JUDAS_DISABLE_POSITION_BATCH', None)
    if mode == 'a':
        os.environ.pop('JUDAS_PARALLEL_MAP', None)
    else:
        os.environ['JUDAS_PARALLEL_MAP'] = mode


def loop_motor(source):
    return """
function closest(points, lateral, distances, z) {
    let nearest=10000;
    for(let i=0;i<points.length;i++) {
        const dz=points[i]+z;
        distances[i]=Math.hypot(dz,lateral[i]+Math.sin(dz));
        nearest=Math.min(nearest,distances[i]);
    }
    return nearest;
}
function priority(distances, lateral, z) {
    let best=-10;
    for(let i=0;i<distances.length;i++) {
        const bearing=Math.atan2(lateral[i],distances[i]);
        const facing=Math.cos(bearing+z);
        best=Math.max(best,facing/(1+distances[i]));
    }
    return best;
}
function total(distances) {
    let sum=0;
    for(let i=0;i<distances.length;i++) sum+=distances[i];
    return sum;
}
""" + source.replace('this.entity=entity;', '''
    this.points=new Float64Array(4096);
    this.lateral=new Float64Array(4096);
    this.distances=new Float64Array(4096);
    for(let i=0;i<4096;i++) {
        this.points[i]=i*.125;
        this.lateral[i]=1+(i%7)*.125;
    }
    this.entity=entity;''').replace('    let velocity=motor.velocity;', '''
    const z=pose.position.z;
    const clearance=closest(this.points,this.lateral,this.distances,z);
    const score=priority(this.distances,this.lateral,z);
    const range=total(this.distances);
    const speed=Math.min(this.properties.speed,1+clearance+.1*score+range*1e-8);
    let velocity=motor.velocity;''').replace('mul(direction,this.properties.speed)', 'mul(direction,speed)')


def spatial_motor(game, source):
    # Real scene markers and a pushable crate. No packed script-side inputs.
    scene = game / 'Scenes/main.judas'
    markers = ''.join(f'\nobject {14+i} "Waypoint {i}"\n  position {1+i%11} 0 {-i*.125}\n'
                      '  rotation 1 0 0 0\n  scale 1 1 1\nend\n' for i in range(1023))
    scene.write_text(scene.read_text().replace('next-id 14', 'next-id 1037') + markers)
    return source.replace('this.entity=entity;', '''
    this.targets=[world.entity(8)];
    for(let i=14;i<1037;i++) this.targets.push(world.entity(i));
    this.entity=entity;''').replace('    let velocity=motor.velocity;', '''
    if(!this.checked) {
        const probe=[world.entity(14)];
        const first=Math.min(...probe.map(e=>e.transform.position.x));
        probe[0].id='15';
        const next=Math.min(...probe.map(e=>e.transform.position.x));
        let calls=0, stale=false;
        Object.defineProperty(probe[0],'transform',{get(){calls++;return {position:{x:calls}};}});
        const custom=Math.min(...probe.map(e=>e.transform.position.x+e.transform.position.x));
        const missing=[world.entity(999999)];
        try {Math.min(...missing.map(e=>e.transform.position.x));} catch(error) {stale=true;}
        if(first!==1||next!==2||calls!==2||custom!==3||!stale) throw new Error('snapshot guards');
        this.checked=true;
    }
    const x=pose.position.x,z=pose.position.z;
    const nearest=Math.min(...this.targets.map(e=>Math.hypot(
        e.transform.position.x-x,e.transform.position.z-z)));
    const speed=Math.min(this.properties.speed,2+nearest*.1);
    let velocity=motor.velocity;''').replace('mul(direction,this.properties.speed)', 'mul(direction,speed)')


def velocity_motor(game, source):
    scene = game / 'Scenes/main.judas'
    text = scene.read_text()
    settings = text[text.index('  motor.enabled'):text.index('  ui.asset', text.index('  motor.enabled'))]
    extras = ''.join(f'\nobject {i} "Follower {i}"\n{settings}  position {i*3} 1 6\n'
                     '  rotation 1 0 0 0\n  scale 1 1 1\nend\n' for i in range(14, 77))
    scene.write_text(text.replace('next-id 14', 'next-id 77') + extras)
    return source.replace('this.entity=entity;', '''
    this.group=[entity.character];
    for(let i=14;i<77;i++) this.group.push(world.entity(i).character);
    this.entity=entity;''').replace('motor.velocity=velocity;', '''
    const group=this.group;
    if(!this.checked) {
        const stale=world.entity(14).character;
        stale.id='999999';
        const broken=[motor,stale];
        const intent={x:3,y:0,z:0};
        let failed=false;
        try {for(const m of broken) m.velocity=intent;} catch(error) {failed=true;}
        if(!failed||motor.velocity.x!==3) throw new Error('missing prefix write');
        let calls=0;
        const custom={get x(){return ++calls;},y:0,z:0};
        const pair=[motor,motor];
        for(const m of pair) m.velocity=custom;
        if(calls!==2||motor.velocity.x!==2) throw new Error('lost ordered getter');
        this.checked=true;
    }
    for(const m of group) m.velocity=velocity;
    if(group[63].velocity.z!==motor.velocity.z) throw new Error('late velocity');
    ''').replace('mul(direction,this.properties.speed)', 'mul(direction,3)')


def check(build, launcher, evidence, loops=False, spatial=False, velocity=False):
    labels = ('closest', 'priority', 'total') if loops else ('distance', 'near', 'score', 'extent', 'slope')
    sizes = (4096,)*3 if loops else (4096,1024,2048,8192,8192)
    kind = 'loop' if loops else 'map'
    if spatial:
        labels, sizes, kind = ('nearest',), (1024,), 'loop'
    evidence.mkdir()
    with TemporaryDirectory(dir=evidence) as tmp:
        work = Path(tmp)
        game = work / 'Lab'
        shutil.copytree(REPO / 'projects/browser_player_lab', game, ignore=shutil.ignore_patterns('Saves', '.cache'))
        motor = game / 'Assets/motor.js'
        # An authored speed limiter. The closest obstacle along
        # the track controls the motor's speed, including after restore.
        source = loop_motor(motor.read_text()) if loops else motor.read_text().replace('this.entity=entity;', '''
    this.near=Array.from({length:1024},(_,i)=>i*.125);
    this.targets=Array.from({length:2048},(_,i)=>i*.125);
    this.obstacles=Array.from({length:4096},(_,i)=>i*.125);
    this.terrain=Array.from({length:8192},(_,i)=>i*.125);
    this.entity=entity;''').replace('    let velocity=motor.velocity;', '''
    const z=pose.position.z;
    const clearance=Math.min(...this.obstacles.map(x=>Math.hypot(x+z,1+Math.sin(x+z))));
    const near=Math.min(...this.near.map(x=>Math.hypot(x+z,1+Math.sin(x+z))));
    const score=Math.max(...this.targets.map(x=>Math.cos(x+z)/(1+Math.abs(x+z))));
    const extent=Math.max(...this.terrain.map(x=>x+z));
    const slope=Math.max(...this.terrain.map(x=>Math.sin(x+z)*Math.cos(x-z)+Math.sin(2*x+z)));
    const speed=Math.min(this.properties.speed,1+clearance,1+near,extent,4.5+score-slope*.1);
    let velocity=motor.velocity;''').replace('mul(direction,this.properties.speed)', 'mul(direction,speed)')
        if spatial:
            source = spatial_motor(game, motor.read_text())
        if velocity:
            source = velocity_motor(game, motor.read_text())
            labels = ()
        motor.write_text(source)
        args = SimpleNamespace(build=build, project=next(game.glob('*.judasproj')), launcher=launcher,
                               graphics='vulkan', profile_depth=None, timing_from=60)
        package = work / 'Impact'
        replay.export('native', package, evidence, args)
        entry = work / launcher.name
        shutil.copy2(launcher, entry)
        for mode in ('b01a' if spatial else '0a' if velocity else '01a'):
            select(mode, velocity)
            os.environ['JUDAS_TRACE_MAP'] = '1'
            result = play(evidence, entry)
            if mode == ('b' if spatial else '0'):
                reference = result
            for name in ('start', 'load'):
                trace = (result / (name + '.trace')).read_text()
                samples = re.findall(rf'JudasJS {kind}\] rows=(\d+) workers=(\d+) ns=(\d+) preferred=(\d+)', trace)
                if spatial:
                    snaps = re.findall(r'JudasJS snapshot\] rows=1024 ns=(\d+)', trace)
                    require(len(snaps) == len(samples), 'snapshot count')
                    if mode == 'b':
                        require(not snaps, 'ordinary getter control used a snapshot')
                        continue
                    require(len(snaps) == (110 if name == 'start' else 90), 'missing entity snapshots')
                    print(mode, name, 'snapshot ns', statistics.median(map(int, snaps)))
                if velocity:
                    counts = re.findall(r'JudasJS velocity\] rows=(\d+)', trace)
                    expected = 110 if name == 'start' else 90
                    require(counts == ([] if mode == '0' else ['64']*expected), 'velocity batch count')
                else:
                    require(len(samples) >= len(labels) and len(samples) % len(labels) == 0, 'missing numeric maps')
                for i, label in enumerate(labels):
                    batch = samples[i::len(labels)]
                    require(all(int(v[0]) == sizes[i] for v in batch), 'map order')
                    active = sum(int(v[1]) > 0 for v in batch)
                    if mode == '0':
                        require(active == 0, 'serial control dispatched workers')
                    elif mode == '1':
                        require(active > 0, 'forced workers did no work')
                    else:
                        require(not any(int(v[1]) for v in batch[:5]), 'missing serial warmup')
                    print(mode, name, label, active, len(batch), statistics.median(int(v[2]) for v in batch))
                a, b = reference / (name + '.log'), result / (name + '.log')
                require(rows(a) == rows(b) and probes(a) == probes(b), 'changed trajectory or script state')
            for name in ('first.png', 'third.png', 'loaded.png', 'reset.png'):
                require(digest(reference / name) == digest(result / name), 'changed image ' + name)
        print('PASS worker dispatch, save, restore, reset and images')
        del os.environ['JUDAS_TRACE_MAP']
        for width, height in ((1280, 720), (1920, 1080)):
            args.size = f'{width}x{height}'
            args.route = work / 'route.txt'
            args.route.write_text(f'''FRAMES 300
FRAME_SECONDS 0.016666667
ENTITY 13
EXPECT_VIEWPORT {width} {height} 4
AXIS move_y 1 5 200
ACTION jump 1 90 91
PRESENT_ALL
''')
            args.profile_depth, args.timing_from = None, 60
            for trial, mode in enumerate('b0aa0b' if spatial else '0aa0'):
                select(mode, velocity)
                out = evidence / f'{height}-{trial}-{mode}'
                out.mkdir()
                obs = replay.launch('native', package, out, args)
                obs['workload'] = json.loads((out / 'workload.json').read_text())['frames']
                require(any(-3.9 < json.loads(line.split('PLAYER_PROBE ')[1])['velocity']['z'] < -2
                            for line in obs['messages'] if 'PLAYER_PROBE ' in line), 'speed limiter never engaged')
                if not trial:
                    control = obs
                require(obs == control, 'changed timing run gameplay')
        args.profile_depth, args.timing_from = 4, None
        for trial, mode in enumerate('a0bb0a' if spatial else 'a00a'):
            select(mode, velocity)
            out = evidence / f'profile-{trial}-{mode}'
            out.mkdir()
            obs = replay.launch('native', package, out, args)
            require(obs['samples'] == control['samples'] and obs['messages'] == control['messages'],
                    'changed profiled gameplay')
            frames = json.loads((out / 'profile.json').read_text())['frames']
            times = [s['inclusive_ns'] / 1000 for f in frames for s in f['scopes']
                     if s['thread'] == f['main_thread'] and s['name'] in ('JudasJS fixedUpdate', 'JavaScript fixedUpdate')]
            require(len(times) >= 100, 'missing fixed callbacks')
            print('fixedUpdate median us', mode, statistics.median(times))


if __name__ == '__main__':
    check(*(Path(p).resolve() for p in sys.argv[1:4]), loops=sys.argv[4:] == ['--loops'],
          spatial=sys.argv[4:] == ['--spatial'], velocity=sys.argv[4:] == ['--velocity'])
