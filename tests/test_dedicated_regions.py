"""Linux process acceptance for loopback-only dedicated streamed worlds."""
import argparse
from contextlib import ExitStack
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import signal
import socket
import subprocess
import tempfile
import time

SCRIPT = """import {console,entity,network,scenes,saves} from 'judas';
export const properties = {};
export default class {
 constructor(){ this.state={count:7,key:''}; }
 host(){
   network.host({address:'127.0.0.1',port:network.launch.port,controls:['interact']});
   this.record=network.replicate(entity(30),{owner:'host',state:{count:this.state.count}});
 }
 start(){
   if(!network.launch.dedicated)return;
   entity(30).transform={position:{x:7,y:1,z:0}};
   this.host();
   this.depot=scenes.requestRegion('depot');
   this.yard=scenes.requestRegion('yard');
   this.phase='load';
 }
 restore(){
   if(this.state.count!==9 || entity(30).transform.position.x!==9 ||
      this.state.key!=='region:yard:30' || saves.resolve(this.state.key) ||
      scenes.resolveRegionEntity('depot',30).transform.position.x!==12 ||
      scenes.unloadRegion('depot'))
     throw new Error('lost shutdown state or depot pin');
   this.host();
   this.yard=scenes.requestRegion('yard');
   this.phase='wake';
 }
 fixedUpdate(){
   if(!network.launch.dedicated || network.status!=='listening')return;
   const yard=scenes.regions.find(r=>r.id==='yard');
   const depot=scenes.regions.find(r=>r.id==='depot');
   if(this.phase==='load' && yard.state==='active' && depot.state==='active'){
     const sign=scenes.resolveRegionEntity('yard',30);
     let refused=0;
     try{network.replicate(sign);}catch(e){refused++;}
     try{scenes.adopt(entity(30),'yard');}catch(e){refused++;}
     if(refused!==2 || !scenes.pinRegion('depot','open',true))
       throw new Error('ownership guard');
     this.state.key=saves.reference(sign);
     sign.transform={position:{x:17,y:1,z:0}};
     scenes.resolveRegionEntity('yard',31).destroy();
     scenes.resolveRegionEntity('depot',30).transform={position:{x:12,y:1,z:0}};
     scenes.releaseRegion(this.depot);
     scenes.releaseRegion(this.yard);
     this.phase='release';
   }else if(this.phase==='release' && yard.state==='unloaded' && depot.pins.includes('open')){
     if(saves.resolve(this.state.key))throw new Error('stale sign');
     this.phase='ready';
     console.log('yard unloaded depot pinned guards passed');
   }else if(this.phase==='wake' && yard.state==='active' && depot.pins.includes('open')){
     const sign=saves.resolve(this.state.key);
     if(sign.transform.position.x!==17 || scenes.owner(sign)!=='yard' ||
        scenes.resolveRegionEntity('yard',31))throw new Error('lost yard state');
     this.phase='ready';
     console.log('yard woke sign restored tombstone intact depot pinned');
   }
   if(this.phase==='ready' && this.state.count===7){
     for(const p of network.peers){
       if(p.connected && p.id!=='host' && network.input(p.id).interact){
         this.state.count=9;
         entity(30).transform={position:{x:9,y:1,z:0}};
         this.record.state={count:9};
         console.log('accepted delivery after checkpoint');
       }
     }
   }
 }
}
"""


def fixture(root, mounted):
    game = root / 'game'
    shutil.copytree(Path(__file__).resolve().parents[1] / 'projects/connected_workshop', game)
    project = game / 'connected_workshop.judasproj'
    doc = json.loads(project.read_text())
    world = '68543e4d3ced9f926db7e54dc40ea1ae'
    doc['data']['worldManifest'] = world
    project.write_text(json.dumps(doc))
    (game / 'Assets/scripts/game.js').write_text(SCRIPT)
    depot = game / 'Scenes/depot.judas'
    scene = json.loads((game / 'Scenes/workshop.judas').read_text())
    scene['data']['objects'] = [o for o in scene['data']['objects'] if o['id'] in (30, 31)]
    depot.write_text(json.dumps(scene))
    source = 'Mods/yard/Scenes/yard.judas' if mounted else 'Scenes/depot.judas'
    manifest = game / 'Assets/map.judasworld'
    manifest.write_text('JudasWorld 1\n'
                        'region "depot" "Scenes/depot.judas" 0 0 0 0 0 0 1 20 10 10 0 "snapshot" 65536 ""\n'
                        f'region "yard" "{source}" 20 0 0 0 0 0 1 20 10 10 0 "snapshot" 65536 ""\n')
    (game / 'Assets/map.judasworld.judasmeta').write_text(
        f'JudasAssetMeta 1\nid "{world}"\ntype world\nsource "Assets/map.judasworld"\n')
    return project


def check(root, server, helper, mounted):
    project = fixture(root, mounted)
    env = dict(os.environ, HOME=str(root), XDG_DATA_HOME=str(root / 'data'),
               XDG_CONFIG_HOME=str(root / 'config'), XDG_CACHE_HOME=str(root / 'cache'))
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        port = str(sock.getsockname()[1])
    command = [server, project, port, '0']

    def run(*args, refuse='', environment=env):
        result = subprocess.run(args, env=environment, timeout=90, text=True, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT)
        assert result.returncode == (1 if refuse else 0), result.stdout
        if refuse:
            assert refuse in result.stdout and 'dedicated initialized' not in result.stdout, result.stdout
            print('PASS refused before startup', refuse)
        return result.stdout

    def select(version, environment=env):
        result = run(helper, 'select', project, version, environment=environment)
        print(result.strip())
        return re.search(r'signature ([a-f0-9]{64})', result)[1]

    pin = select('1.0.0') if mounted else 'base'
    if mounted:
        alternate = dict(env, XDG_DATA_HOME=str(root / 'other-client-data'))
        alternate_pin = select('1.1.0', alternate)
        assert alternate_pin != pin
    run(*command, refuse='--stream-regions')
    options = ['--stream-regions', pin]
    save = ['--checkpoint', 'delivery', '--autosave-seconds', '0', '--save-on-stop']
    restore = ['--restore', 'delivery']

    def generations():
        return {f.name: hashlib.sha256(f.read_bytes()).hexdigest()
                for f in root.rglob('DedicatedSlots/delivery.*')}

    def stage(label, args, expected):
        with ExitStack() as stack:
            def launch(name, *params, environment=env):
                path = root / (label + '-' + name + '.log')
                out = stack.enter_context(path.open('w'))
                proc = subprocess.Popen(['stdbuf', '-oL', '-eL', *params], env=environment, stdout=out,
                                        stderr=subprocess.STDOUT)
                stack.callback(proc.wait)
                stack.callback(proc.kill)
                return proc, path

            def wait(pair, marker='', code=0):
                proc, path = pair
                deadline = time.monotonic() + 90
                while time.monotonic() < deadline:
                    log = path.read_text()
                    if marker and marker in log:
                        return log
                    if proc.poll() is not None:
                        if not marker and proc.returncode == code:
                            return path.read_text()
                        break
                    time.sleep(.04)
                raise AssertionError((label, marker, path.read_text()))

            host = launch('host', *command, *args)
            if label == 'partial':
                wait(host, 'partial install')
                host[0].terminate()
                log = wait(host, code=2)
                assert 'streaming transaction pending at shutdown' in log, log
                assert 'final checkpoint failed' in log and 'checkpoint committed' not in log, log
                print('PASS frozen partial install refused')
                return
            marker = 'yard woke sign restored tombstone intact depot pinned' if expected == 9 else (
                'yard unloaded depot pinned guards passed')
            wait(host, marker)
            print('PASS', label, marker)
            if not expected:
                host[0].terminate()
                log = wait(host, code=2)
                assert 'slot belongs' in log and 'final checkpoint failed' in log, log
                return
            if expected == 7:
                host[0].send_signal(signal.SIGUSR1)
                wait(host, 'checkpoint committed')
                assert 'delivery.save' in generations()
                # Same project and loadout, different registered region bytes.
                other = root / 'changed'
                shutil.copytree(project.parent, other)
                with (other / 'Scenes/depot.judas').open('a') as out:
                    out.write('\n')
                wait(launch('incompatible', helper, 'observe', other / project.name, port, '0'))
                wait(host, '"rejected":1')
                print('PASS incompatible scene rejected before publication')
                if mounted:
                    wait(launch('loadout', helper, 'observe', project, port, '0',
                                environment=alternate))
                    wait(host, '"rejected":2')
                    print('PASS matching scenes with different package version rejected')
            client = launch('client', helper, 'observe', project, port, str(expected))
            log = wait(client, f'observed {expected} entry ')
            identity = re.search(r'observed \d+ entry (\S+)', log)[1]
            if expected == 7:
                wait(host, 'accepted delivery after checkpoint')
            host[0].terminate()
            log = wait(host)
            wait(client)
            if expected == 7:
                assert 'final checkpoint verified' in log, log
            else:
                assert 'restored slot=delivery recovered=0' in log, log
            for line in log.splitlines():
                if line.startswith(('Dedicated checkpoint committed', 'Dedicated final checkpoint',
                                    'Dedicated restored', 'JS: accepted delivery')):
                    print(line)
            print('PASS linked cold client', expected, 'entry', identity)
            return identity

    first = stage('fresh', [*options, *save, '--status-seconds', '1'], 7)
    before = generations()
    assert set(before) == {'delivery.save', 'delivery.previous'} and len(set(before.values())) == 2, before
    print('PASS verified shutdown and distinct manual generation', before)
    second = stage('restart', [*options, *restore], 9)
    assert first != second and generations() == before
    changed = root / 'changed' / project.name
    run(server, changed, port, '0', *options, *restore, refuse='Content fingerprint changed')
    assert generations() == before
    if mounted:
        other = select('1.1.0')
        assert other == alternate_pin and other != pin
        run(*command, *options, *restore, refuse='loadout mismatch')
        options = ['--stream-regions', other]
        run(*command, *options, *restore, refuse='mod loadout/contract mismatch')
        stage('conflict', [*options, *save], 0)
        assert generations() == before
        print('PASS incompatible shutdown refused, both generations unchanged')

    else:
        # Hold installation across many frame boundaries without a production hook.
        game = project.parent
        manifest = game / 'Assets/map.judasworld'
        # Both regions reference the enlarged depot. Each prepares about 8.6 MiB
        # (scene text plus three SceneObject copies). Reserve 9 MiB apiece so
        # the 16 MiB pending cap admits depot first, independent of worker timing.
        regions = manifest.read_text()
        assert regions.count('"snapshot" 65536 ') == 2
        manifest.write_text(regions.replace('"snapshot" 65536 ', f'"snapshot" {9 * 1024 * 1024} ').replace(
            'JudasWorld 1', 'JudasWorld 1\nbudget 2 1 2 16777216 67108864 16777216 67108864'))
        depot = game / 'Scenes/depot.judas'
        scene = json.loads(depot.read_text())
        objects = scene['data']['objects']
        objects.extend(dict(objects[0], id=i) for i in range(100, 612))
        depot.write_text(json.dumps(scene))
        (game / 'Assets/scripts/game.js').write_text(SCRIPT.replace(
            "if(this.phase==='load'",
            f"if(depot.state==='installing' && depot.entities==={len(objects)} && yard.state==='blocked')"
            "console.log('partial install');"
            "if(this.phase==='load'"))
        stage('partial', [*options, '--checkpoint', 'unfinished', '--save-on-stop'], 0)
        assert not list(root.rglob('DedicatedSlots/unfinished.*')) and generations() == before


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--server', required=True)
    parser.add_argument('--helper', required=True)
    args = parser.parse_args()
    for mounted in (False, True):
        print('Testing', 'mounted data-only scene' if mounted else 'base scenes')
        with tempfile.TemporaryDirectory() as temp:
            check(Path(temp), args.server, args.helper, mounted)
