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

    control = ['--admission-control', '--status-seconds', '1']
    for flags in [['--admission-control'], [*control, '--admission-control'],
                  ['--admission-control', '--status-seconds', '0']]:
        result = subprocess.run([*command, *flags], env=env, timeout=5, capture_output=True, text=True)
        assert result.returncode == 1 and 'admission-control' in result.stderr, result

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
        assert 'admission' not in row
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


        def observe(name, mode):
            return launch(name, observer, '--rig-observer', project, port, root/name, mode)

        def finish(client):
            assert client[0].wait(timeout=20) == 0, client[1].read_text()

        pair = host('controlled', *control, '--checkpoint', 'control', '--save-on-stop',
                    '--autosave-seconds', '0')
        proc, path = pair
        first = observe('first', 'live')
        wait(first, lambda log: 'OBSERVED ' in log, 90)
        wire = observe('wire', 'resume')
        wait(wire, lambda log: 'WIRE READY' in log, 90)
        proc.send_signal(signal.SIGRTMIN)
        held = until(pair, lambda r: r['admission']['held'])
        roster = [{'id': '1', 'connected': True}, {'id': '2', 'connected': True}]
        assert held['admission'] == dict(held=True, reason='maintenance', refusals=0, roster=roster)
        proc.send_signal(signal.SIGRTMIN)  # repeated hold must never toggle
        (root/'wire').touch()
        finish(wire)
        second = observe('second', 'retry')
        wait(second, lambda log: 'disconnected before welcome' in log, 90)
        refused = until(pair, lambda r: r['admission']['refusals'] == 1)
        roster[1]['connected'] = False
        assert refused['admission'] == dict(held=True, reason='maintenance', refusals=1, roster=roster)
        assert refused['network']['rejected'] >= held['network']['rejected'] + 2
        assert refused['network']['disconnects'] == refused['network']['connectedClients'] == 1
        assert first[0].poll() is None
        print('PASS held, remote resume rejected, reserved peer and refused join', refused['admission'])

        proc.send_signal(signal.SIGRTMIN + 1)
        opened = until(pair, lambda r: r['fixedSteps'] > refused['fixedSteps'] and not r['admission']['held'])
        assert opened['admission']['reason'] is None
        (root/'second').touch()
        wait(second, lambda log: 'OBSERVED ' in log, 90)
        live = until(pair, lambda r: r['fixedSteps'] > opened['fixedSteps'] and
                     r['network']['connectedClients'] == 2)
        assert [p['id'] for p in live['admission']['roster'] if p['connected']] == ['1', '3']
        proc.send_signal(signal.SIGRTMIN)
        until(pair, lambda r: r['fixedSteps'] > live['fixedSteps'] and r['admission']['held'])
        (root/'first').touch()  # original peer still drives authoritative input during hold
        finish(first)
        finish(second)
        stop(pair)
        assert 'final checkpoint verified' in path.read_text()
        print('PASS resumed, same refused observer joined, first peer input reached both under renewed hold')

        restored = host('restart', *control, '--restore', 'control')
        row = until(restored, lambda r: r['checkpoint']['restore'] == 'primary')
        assert row['admission'] == dict(held=False, reason=None, refusals=0, roster=[])
        finish(observe('after-restart', 'empty'))
        stop(restored)
        print('PASS verified shutdown while held, cold restore open with empty roster, new join')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--server', type=Path, required=True)
    parser.add_argument('--observer', type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        check(Path(temp), args.server.resolve(), args.observer.resolve())
