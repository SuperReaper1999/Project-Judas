"""Cold restart and retirement with real loopback observer processes."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import shutil
import signal
import socket
import subprocess
import tempfile
import time

SCRIPT = """import {network,console,entity,world} from 'judas';
export const properties = {};
export default class {
 constructor(){ this.state={actor:'', hp:100, retired:false}; }
 start(){
   if(!network.launch.dedicated)return;
   const actor=world.spawnPrefab('99999999999999999999999999999991',{position:{x:1,y:3,z:2}});
   this.state.actor=actor.id;
   actor.transform={position:{x:7,y:3,z:2}};
   this.state.hp-=27;
   this.fresh=true;
   this.publish();
 }
 restore(){
   const actor=entity(this.state.actor);
   if(this.state.hp!==73 || (this.state.retired ? actor?.valid : !actor?.valid))
     throw new Error('invalid restored infected');
   if(!this.state.retired && actor.animation.info.speed!==0.625)
     throw new Error('lost saved animation playback speed');
   console.log('restored infected '+this.state.actor);
   this.publish();
 }
 publish(){
   network.host({address:'127.0.0.1',port:network.launch.port,controls:['interact']});
   if(!this.state.retired){
     const actor=entity(this.state.actor);
     this.record=network.replicate(actor,{state:{key:this.state.actor,hp:this.state.hp}});
   }
 }
 fixedUpdate(){
   if(!network.launch.dedicated)return;
   if(network.status!=='listening')return;
   if(this.fresh){
     const animation=entity(this.state.actor).animation;
     if(!animation.info.ready)return;
     animation.speed=0.625;
     this.fresh=false;
   }
   if(!this.ready){this.ready=true;console.log('rig ready');}
   if(this.state.retired)return;
   for(const peer of network.peers){
     if(peer.connected && peer.id!=='host' && network.input(peer.id).interact){
       entity(this.state.actor).destroy();
       this.state.retired=true;
       console.log('infected removed');
       return;
     }
   }
 }
}
"""


def fixture(root):
    repo = Path(__file__).resolve().parents[1]
    game = root / 'game'
    shutil.copytree(repo / 'projects/connected_workshop', game)
    assets = game / 'Assets'
    (assets / 'scripts/game.js').write_text(SCRIPT)
    source = repo / 'tests/fixtures/animation'
    for suffix in ('', '.judasmeta'):
        shutil.copyfile(source / 'Assets' / ('bend_bar.glb' + suffix), assets / ('bend_bar.glb' + suffix))
    scene = (source / 'ragdoll.judas').read_text()
    actor = scene.split('object 10 ', 1)[1].split('\nend', 1)[0]
    prefab = scene.split('\nobject ', 1)[0] + '\nobject 10 ' + actor + '\nend\n'
    (assets / 'infected.judasprefab').write_text(prefab.replace('"Wave bar"', '"Infected"'))
    (assets / 'infected.judasprefab.judasmeta').write_text(
        'JudasAssetMeta 1\nid "99999999999999999999999999999991"\ntype prefab\nsource ""\n')
    return game / 'connected_workshop.judasproj'


def check(root, server, observer):
    game = fixture(root)
    env = dict(os.environ, HOME=str(root), XDG_DATA_HOME=str(root / 'data'),
               XDG_CONFIG_HOME=str(root / 'config'), XDG_CACHE_HOME=str(root / 'cache'))
    prior = None
    for stage in range(3):
        with ExitStack() as stack:
            def launch(name, *args):
                path = root / f'{stage}-{name}.log'
                out = stack.enter_context(path.open('w'))
                child = subprocess.Popen(['stdbuf', '-oL', '-eL', *args], env=env,
                                         stdout=out, stderr=subprocess.STDOUT)
                stack.callback(child.wait)
                stack.callback(child.kill)
                return child, path

            def wait(proc, marker=None):
                child, path = proc
                until = time.monotonic() + 90
                while time.monotonic() < until:
                    log = path.read_text()
                    if marker and marker in log:
                        return log
                    if child.poll() is not None:
                        if not marker and child.returncode == 0:
                            return log
                        break
                    time.sleep(.04)
                raise AssertionError(path.name + '\n' + path.read_text() + '\n' + host[1].read_text())

            with socket.socket() as sock:
                sock.bind(('127.0.0.1', 0))
                port = str(sock.getsockname()[1])
            flags = ['--restore', 'rig'] if stage else []
            host = launch('host', server, game, port, '0', '--checkpoint', 'rig',
                          '--autosave-seconds', '0', *flags)
            log = wait(host, 'rig ready')
            assert ('restored infected' in log) == bool(stage), log

            def join(name, mode='live'):
                return launch(name, observer, '--rig-observer', game, port,
                              root / f'{stage}-{name}.signal', mode)

            if stage == 2:
                wait(join('fresh', 'empty'))
                print('PASS retired rig absent after second cold restart')
                continue

            def observe(proc):
                line = wait(proc, 'OBSERVED ').split('OBSERVED ', 1)[1].splitlines()[0]
                identity, state = line.split(' ', 1)
                return identity, json.loads(state)

            clients = [join('first')]
            result = observe(clients[0])
            clients.append(join('second'))
            assert observe(clients[1]) == result
            clients.append(join('late'))
            assert observe(clients[2]) == result
            assert result[1]['hp'] == 73 and result[1]['key']
            print('PASS three independent rig observers', result, flush=True)
            if prior:
                assert prior[0] != result[0] and prior[1] == result[1]
                (root / '1-first.signal').touch()
                wait(host, 'infected removed')
                for client in clients:
                    wait(client)
                wait(join('after', 'empty'))
            prior = result
            before = host[1].read_text().count('checkpoint committed')
            host[0].send_signal(signal.SIGUSR1)
            until = time.monotonic() + 15
            while host[1].read_text().count('checkpoint committed') <= before:
                assert time.monotonic() < until, host[1].read_text()
                time.sleep(.05)
            # No shutdown save or disconnect checkpoint can replace the measured cut.
            host[0].kill()
            host[0].wait()


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--server', type=Path, required=True)
    parser.add_argument('--observer', type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        check(Path(temp), args.server.resolve(), args.observer.resolve())
