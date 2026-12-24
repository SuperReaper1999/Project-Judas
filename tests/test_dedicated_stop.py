"""Linux loopback shutdown proof. File leases hold a real worker between capture and commit."""
import argparse
from contextlib import ExitStack
import fcntl
import os
from pathlib import Path
import re
import signal
import socket
import subprocess
import tempfile
import time


def check(root, server, observer, stall=False):
    from test_dedicated_runtime_rig import fixture
    project = fixture(root)
    script = project.parent/'Assets/scripts/game.js'
    script.write_text(script.read_text().replace("actor:''", "ticks:0,actor:''").replace(
        ' fixedUpdate(){', ' fixedUpdate(){this.state.ticks++;').replace(
        ' restore(){', " restore(){console.log('saved ticks '+this.state.ticks);"))
    env = dict(os.environ, HOME=str(root), XDG_DATA_HOME=str(root/'data'),
               XDG_CONFIG_HOME=str(root/'config'), XDG_CACHE_HOME=str(root/'cache'))
    with ExitStack() as stack:
        def launch(name, *args):
            path = root/(name+'.log')
            out = stack.enter_context(path.open('w'))
            proc = subprocess.Popen(['stdbuf','-oL','-eL',*args], env=env, stdout=out,
                                    stderr=subprocess.STDOUT)
            stack.callback(proc.wait, timeout=5)
            stack.callback(proc.kill)
            return proc, path

        def wait(pair, marker):
            proc, path = pair
            deadline = time.monotonic()+90
            while time.monotonic()<deadline:
                data = path.read_text()
                if marker in data:
                    return data
                if proc.poll() is not None:
                    break
                time.sleep(.02)
            raise AssertionError((marker, path.read_text()))

        def finish(pair, code=0, sig=None):
            proc, path = pair
            if sig:
                proc.send_signal(sig)
            assert proc.wait(timeout=10)==code, path.read_text()
            return path.read_text()

        def host(name, *flags, duration='0'):
            nonlocal port
            with socket.socket() as sock:
                sock.bind(('127.0.0.1',0))
                port = str(sock.getsockname()[1])
            return launch(name,server,project,port,duration,*flags)

        def receipt(log, cause):
            match = re.search(r'Dedicated final checkpoint verified reason='+cause+
                              r' slot=rig fixedSteps=(\d+) bytes=(\d+)', log)
            assert match and log.count('final checkpoint')==1, log
            steps, size = map(int, match.groups())
            assert steps and size and f'stopped: fixedSteps={steps} ' in log, log
            print(match[0], flush=True)
            return steps

        port = ''
        opts = ('--checkpoint','rig','--autosave-seconds','0','--save-on-stop')
        load = ('--restore','rig')
        assert 'requires --checkpoint' in finish(host('invalid','--save-on-stop'),1)
        assert 'repeated' in finish(host('duplicate',*opts,'--save-on-stop'),1)
        legacy = host('legacy','--checkpoint','rig','--autosave-seconds','0')
        wait(legacy,'rig ready')
        assert 'final checkpoint' not in finish(legacy,sig=signal.SIGTERM)
        assert not list(root.rglob('*.save'))
        early = finish(host('early',*opts,duration='0.000001'),2)
        assert 'no completed authoritative step' in early and not list(root.rglob('*.save')), early
        first = host('first',*opts)
        wait(first,'rig ready')
        total = receipt(finish(first,sig=signal.SIGINT),'SIGINT')
        slot, = root.rglob('DedicatedSlots/rig.save')
        second = host('second',*load,*opts)
        assert f'saved ticks {total}\n' in wait(second,'rig ready')
        trigger = root/'interact'
        client = launch('live',observer,'--rig-observer',project,port,trigger,'live')
        wait(client,'OBSERVED ')
        # A write lease blocks the worker opening the old generation. SIGIO
        # proves contention before we issue the late gameplay input.
        mask = signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGIO})
        try:
            with slot.open('r+b') as fd:
                fcntl.fcntl(fd,fcntl.F_SETLEASE,fcntl.F_WRLCK)
                second[0].send_signal(signal.SIGUSR1)
                assert signal.sigtimedwait({signal.SIGIO},5), second[1].read_text()
                trigger.touch()
                wait(second,'infected removed')
                finish(client)
                second[0].send_signal(signal.SIGTERM)
                wait(second,'pending=writing')
                fcntl.fcntl(fd,fcntl.F_SETLEASE,fcntl.F_UNLCK)
        finally:
            signal.pthread_sigmask(signal.SIG_SETMASK, mask)
        log = finish(second)
        assert log.count('checkpoint committed')==2 and 'manual=1' in log, log
        total += receipt(log,'SIGTERM')
        third = host('third',*load)
        assert f'saved ticks {total}\n' in wait(third,'rig ready')
        finish(launch('fresh',observer,'--rig-observer',project,port,root/'unused','empty'))
        assert 'final checkpoint' not in finish(third,sig=signal.SIGINT)
        print('PASS fresh observer sees retirement, exact cumulative ticks',total)
        original = slot.read_bytes()
        failed = host('locked',*load,*opts)
        wait(failed,'rig ready')
        with (slot.parent/'.lock').open('r+b') as lock:
            fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
            refusal = finish(failed,2,signal.SIGTERM)
        assert 'final checkpoint failed reason=SIGTERM slot=rig' in refusal and 'busy' in refusal, refusal
        assert 'verified' not in refusal and slot.read_bytes()==original
        timed = host('timed',*load,*opts,duration='1')
        assert f'saved ticks {total}\n' in wait(timed,'rig ready')
        receipt(finish(timed),'duration')
        print('PASS opt-in, signal, overlapping write, failure preservation and duration')

        if stall:
            # Hold two successive opens so neither individual lease has to
            # exceed Linux's default 45-second automatic lease break.
            assert int(Path('/proc/sys/fs/lease-break-time').read_text())>=40
            original = slot.read_bytes()
            stuck = host('stalled',*load,*opts)
            wait(stuck,'rig ready')
            mask = signal.pthread_sigmask(signal.SIG_BLOCK, {signal.SIGIO})
            try:
                with (slot.parent/'.lock').open('r+b') as lock, slot.open('r+b') as fd:
                    for file in (lock,fd):
                        fcntl.fcntl(file,fcntl.F_SETLEASE,fcntl.F_WRLCK)
                    begin = time.monotonic()
                    stuck[0].send_signal(signal.SIGTERM)
                    assert signal.sigtimedwait({signal.SIGIO},5)
                    time.sleep(33)
                    fcntl.fcntl(lock,fcntl.F_SETLEASE,fcntl.F_UNLCK)
                    assert signal.sigtimedwait({signal.SIGIO},5)
                    assert stuck[0].wait(timeout=38)==2, stuck[1].read_text()
                    elapsed = time.monotonic()-begin
            finally:
                signal.pthread_sigmask(signal.SIG_SETMASK, mask)
            log = stuck[1].read_text()
            assert 'shutdown timeout, commit unknown' in log and 'verified' not in log, log
            assert slot.read_bytes()==original and 65<=elapsed<72, elapsed
            print(f'PASS blocked worker failed closed in {elapsed:.2f}s, original unchanged')


if __name__=='__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--server',type=Path,required=True)
    parser.add_argument('--observer',type=Path,required=True)
    parser.add_argument('--stall', action='store_true', help='also exercise real 65-second deadline')
    args=parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        check(Path(tmp),args.server.resolve(),args.observer.resolve(),args.stall)
