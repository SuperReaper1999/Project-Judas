"""Linux operator status with a real headless host and a separate rig observer."""
import argparse
from contextlib import ExitStack
import fcntl
import json
import os
from pathlib import Path
import signal
import socket
import subprocess
import tempfile
import time


def check(root, server, observer):
    from test_dedicated_runtime_rig import fixture
    project = fixture(root)
    env = dict(os.environ, HOME=str(root), XDG_DATA_HOME=str(root/'data'),
               XDG_CONFIG_HOME=str(root/'config'), XDG_CACHE_HOME=str(root/'cache'))
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        port = str(sock.getsockname()[1])
    command = [server, project, port, '0']
    for args in [('-1',), ('0.1',), ('4294967296',), (), ('1','--status-seconds','2')]:
        result = subprocess.run([*command, '--status-seconds', *args], env=env, timeout=5,
                                capture_output=True, text=True)
        assert result.returncode == 1 and 'status' in result.stderr, result

    with ExitStack() as stack:
        def launch(name, *args):
            path = root/(name+'.log')
            out = stack.enter_context(path.open('w'))
            proc = subprocess.Popen(['stdbuf','-oL','-eL',*args],env=env,stdout=out,stderr=subprocess.STDOUT)
            stack.callback(proc.wait,timeout=5)
            stack.callback(proc.kill)
            return proc, path

        def wait(pair, predicate, timeout=15):
            proc, path = pair
            deadline = time.monotonic()+timeout
            while time.monotonic()<deadline:
                log = path.read_text()
                if predicate(log):
                    return log
                if proc.poll() is not None:
                    break
                time.sleep(.04)
            raise AssertionError(path.read_text())

        def host(name, *args):
            pair = launch(name,*command,*args)
            wait(pair, lambda log: 'rig ready' in log,90)
            return pair

        def stop(pair):
            pair[0].send_signal(signal.SIGTERM)
            assert pair[0].wait(timeout=10)==0, pair[1].read_text()

        def reports(log):
            return [json.loads(line.removeprefix('Dedicated status ')) for line in log.splitlines()
                    if line.startswith('Dedicated status ')]

        def until(pair, predicate):
            log = wait(pair,lambda text:any(predicate(row) for row in reports(text)))
            return next(row for row in reports(log) if predicate(row))

        quiet = host('quiet','--status-seconds','0')
        quiet[0].send_signal(signal.SIGUSR2)
        time.sleep(1.1)
        stop(quiet)
        assert not reports(quiet[1].read_text())
        standalone = host('readonly','--status-seconds','60')
        standalone[0].send_signal(signal.SIGUSR2)
        row = until(standalone,lambda r:r['requested'])
        assert row['checkpoint']['state']=='disabled' and row['checkpoint']['slot'] is None
        stop(standalone)
        assert not list(root.rglob('*.save'))

        pair = host('active','--status-seconds','1','--checkpoint','rig','--autosave-seconds','0',
                    '--save-on-stop')
        proc, path = pair
        first = until(pair, lambda r:r['network']['status']=='listening')
        assert first['schema']==1 and first['network']['port']==int(port)
        assert first['network']['connectedClients']==0 and first['network']['replicatedEntities']==1
        assert first['checkpoint']['lastCommitAgeSeconds'] is None and first['checkpoint']['saveOnStop']
        client = launch('observer', observer, '--rig-observer',project,port,root/'interact','live')
        wait(client,lambda log:'OBSERVED ' in log,90)
        live = until(pair,lambda r:r['network']['connectedClients']==1 and r['network']['bytesReceived']>0)
        assert live['network']['bytesSent']>0 and live['network']['snapshotCycles']>0
        assert live['fixedSteps']>first['fixedSteps'] and live['fixedHz']>0
        proc.send_signal(signal.SIGUSR1)
        good = until(pair,lambda r:r['checkpoint']['commits']==1)
        assert good['checkpoint']['lastCommitBytes']>0 and good['checkpoint']['slot']=='rig'
        slot, = root.rglob('DedicatedSlots/rig.save')
        before = slot.read_bytes()
        with (slot.parent/'.lock').open('r+b') as lock:
            fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
            proc.send_signal(signal.SIGUSR1)
            wait(pair,lambda log:'checkpoint refused' in log)
            proc.send_signal(signal.SIGUSR2)
            refused = until(pair,lambda r:r['requested'] and r['checkpoint']['failures']==1)
            assert refused['checkpoint']['lastResult']=='refused' and refused['checkpoint']['commits']==1
            assert slot.read_bytes()==before
        # Hold a live worker at the file-open boundary. Request a second
        # checkpoint and observe that queued work and a failure can coexist.
        mask = signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGIO})
        try:
            with slot.open('r+b') as fd:
                fcntl.fcntl(fd,fcntl.F_SETLEASE,fcntl.F_WRLCK)
                proc.send_signal(signal.SIGUSR1)
                assert signal.sigtimedwait({signal.SIGIO},5), path.read_text()
                proc.send_signal(signal.SIGUSR1)
                waiting = until(pair,lambda r:r['checkpoint']['queued'])
                assert waiting['checkpoint']['state']=='writing' and waiting['checkpoint']['waitingFor']=='worker'
                assert waiting['checkpoint']['lastResult']=='refused' and waiting['checkpoint']['lastCommitBytes']==len(before)
                fcntl.fcntl(fd,fcntl.F_SETLEASE,fcntl.F_UNLCK)
        finally:
            signal.pthread_sigmask(signal.SIG_SETMASK,mask)
        until(pair,lambda r:r['checkpoint']['commits']==3)
        (root/'interact').touch()
        assert client[0].wait(timeout=15)==0,client[1].read_text()
        gone = until(pair,lambda r:r['network']['disconnects']==1 and r['checkpoint']['commits']==4)
        assert gone['network']['connectedClients']==gone['network']['replicatedEntities']==0
        assert gone['checkpoint']['lastResult']=='committed' and gone['checkpoint']['failures']==1
        print('PASS status lifecycle',json.dumps(gone),flush=True)
        stop(pair)
        assert 'final checkpoint verified' in path.read_text()
        reload = host('restored','--status-seconds','1','--restore','rig')
        restored = until(reload,lambda r:r['checkpoint']['restore']=='primary')
        assert restored['checkpoint']['commits']==0 and restored['network']['replicatedEntities']==0
        stop(reload)
        print('PASS defaults, invalid options, on-demand, no-save, client, refusal, recovery and cold restore')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--server', type=Path, required=True)
    parser.add_argument('--observer', type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        check(Path(temp), args.server.resolve(), args.observer.resolve())
