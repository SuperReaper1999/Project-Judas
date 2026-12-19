"""Linux integration gate. Run with --server PATH_TO_JUDAS_SERVER."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import signal
import socket
import subprocess
import tempfile
import time

PROBE = """import {network, console, entity} from 'judas';
export const properties = {};
export default class {
 constructor() { this.state = {ticks:0, item:'tin-22', player:'survivor-24'}; }
 start() {
   console.log('probe fresh');
   entity(100).transform={position:{x:7,y:1,z:3}};
   this.host();
 }
 restore() {
   if(this.state.ticks<1 || this.state.item!=='tin-22' ||
      this.state.player!=='survivor-24' || entity(100).transform.position.x!==7)
     throw new Error('checkpoint state mismatch');
   this.host();
   if(network.launch.port===1) throw new Error('injected restore fault');
   console.log('probe restored '+this.state.ticks);
 }
 host() {
   network.host({address:'127.0.0.1',port:network.launch.port,controls:[]});
   this.entry=network.replicate(entity(100),{owner:'host',state:{key:this.state.player}});
 }
 fixedUpdate() {
   this.state.ticks++;
   if(!this.ready && network.status==='listening'){
     this.ready=true;
     console.log('probe ready');
   }
 }
}
"""


def check(server, root):
    game = root / 'project'
    shutil.copytree(Path(__file__).resolve().parents[1] / 'projects/connected_workshop', game)
    script = game / 'Assets/scripts/game.js'
    script.write_text(PROBE)
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        port = sock.getsockname()[1]
    env = dict(os.environ, HOME=str(root), XDG_DATA_HOME=str(root / 'data'),
               XDG_CONFIG_HOME=str(root / 'config'), XDG_CACHE_HOME=str(root / 'cache'))

    def run(label, *flags, writes=0, timer=False, fail=False, launch_port=port):
        log = root / (label + '.log')
        args = ['stdbuf', '-oL', '-eL', server, game / 'connected_workshop.judasproj', str(launch_port), '0', *flags]
        with log.open('w') as out, subprocess.Popen(
                args, env=env, stdout=out, stderr=subprocess.STDOUT) as child:
            try:
                def wait(count=0):
                    deadline = time.monotonic() + 90
                    while time.monotonic() < deadline:
                        text = log.read_text()
                        if child.poll() is not None:
                            assert fail and child.returncode != 0, text
                            return
                        if writes and fail and 'checkpoint refused' in text:
                            return
                        if 'probe ready' in text and text.count('checkpoint committed') >= count:
                            return
                        time.sleep(.05)
                    raise AssertionError(log.read_text())
                wait()
                for i in range(writes):
                    if not timer:
                        child.send_signal(signal.SIGUSR1)
                    wait(i+1)
                if writes and fail:
                    assert child.poll() is None and 'checkpoint refused' in log.read_text(), log.read_text()
                elif fail:
                    assert child.poll() not in (None, 0), log.read_text()
            finally:
                if child.poll() is None:
                    child.kill()  # no shutdown save can rescue an early acknowledgement
                child.wait()
        return log.read_text()

    save = ('--checkpoint', 'yard')
    load = ('--restore', 'yard')
    assert 'probe fresh' not in run('missing', *load, fail=True)
    timed = run('timer', '--checkpoint', 'timed', '--autosave-seconds', '1', writes=2, timer=True)
    assert timed.count('timer=1 disconnect=0 manual=0') >= 2, timed
    assert 'probe restored' in run('timed-restart', '--restore', 'timed')
    assert 'requires --checkpoint' in run('no-slot', '--autosave-seconds', '1', fail=True)
    assert 'nonnegative' in run('negative', *save, '--autosave-seconds', '-1', fail=True)
    run('initial', *save, writes=2)
    slot, = root.rglob('DedicatedSlots/yard.save')
    result = run('callback', *load, fail=True, launch_port=1)
    assert 'injected restore fault' in result and 'probe ready' not in result, result
    result = run('cold', *load, *save, writes=1)
    assert 'probe restored' in result and 'probe fresh' not in result, result
    digest = hashlib.sha256(slot.read_bytes()).digest()
    script.write_text(PROBE + '\n// incompatible revision\n')
    result = run('mismatch', *load, fail=True)
    assert 'probe fresh' not in result and 'probe restored' not in result, result
    result = run('overwrite', *save, writes=1, fail=True)
    assert 'slot belongs' in result and hashlib.sha256(slot.read_bytes()).digest() == digest, result
    script.write_text(PROBE)
    slot.write_bytes(b'truncated')
    assert 'recovered=1' in run('recover', *load)
    slot.with_suffix('.previous').write_bytes(b'truncated')
    result = run('corrupt', *load, fail=True)
    assert 'probe fresh' not in result and 'probe restored' not in result, result
    print('PASS dedicated cold restore, compatible generations, recovery and refusal')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--server', type=Path, required=True)
    with tempfile.TemporaryDirectory() as temp:
        check(parser.parse_args().server.resolve(), Path(temp))
