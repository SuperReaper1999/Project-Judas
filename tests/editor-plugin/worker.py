"""Guarded editor owner/IPC controls. The child mode is a local protocol fixture."""
import json
import os
from pathlib import Path
import subprocess
import sys
import time


def child(case, receipt):
    assert os.read(0, 128) == b'v1 start'
    assert os.getcwd() == '/' and 'JUDAS_EDITOR_PLUGINS' not in os.environ
    desc = subprocess.Popen(['/bin/sleep', '60'], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
    Path(receipt).write_text(f'{os.getpid()} {desc.pid}')
    if case == 'crash':
        os._exit(9)
    if case == 'hang':
        time.sleep(30)
    if case == 'invalid':
        os.write(1, b'v1 1 1 10 nan progress')
        return
    if case == 'large':
        os.write(1, b'x'*129)
        return
    os.write(1, b'v1 1 1 10 0.1 progress')
    if case == 'stale':
        os.write(1, b'v1 1 2 10 0.2 progress')
        return
    cmd = os.read(0, 128)
    if cmd == b'v1 cancel':
        os.write(1, b'v1 2 1 10 0.1 cancelled')
    elif cmd == b'v1 pause':
        os.write(1, b'v1 2 2 10 0.2 paused')
        assert os.read(0, 128) == b'v1 resume'
        os.write(1, b'v1 3 10 10 1 done')


def main(build, out):
    root = Path(__file__).resolve().parents[2]
    out.mkdir()
    plugin = out/'worker.so'
    kit = build/'share/judas/editor-plugin/v1'
    packaged = (build/'SDK_MANIFEST.json').is_file()
    include = kit/'include' if packaged else root/'src/editor'
    sample = kit/'examples/Process.c' if packaged else root/'tools/editor-plugin/Process.c'
    subprocess.run(['cc', '-std=c11', '-shared', '-fPIC', '-I', include,
                    sample, '-o', plugin], check=True)
    env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy', SDL_VIDEODRIVER='x11',
               JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',
               JUDAS_EDITOR_PLUGINS=json.dumps([dict(id='worker',path=str(plugin))]))
    for key in ('DATA','CACHE','CONFIG','STATE'):
        env['XDG_'+key+'_HOME'] = str(out/key)
    for api in ('opengl','vulkan'):
        cases = ['worker','worker-cancel','worker-unload','worker-close']
        if api == 'opengl':
            cases += ['invalid','large','stale','hang','crash']
        for case in cases:
            name = api+'-'+case
            receipt = out/(name+'.pids')
            argv = [sys.executable,'-I','-B',str(Path(__file__).resolve()),'child',case,str(receipt)]
            settings = dict(env, JUDAS_GRAPHICS=api, JUDAS_EDITOR_AUTOTEST=str(out/name),
                            JUDAS_EDITOR_AUTOTEST_PLUGIN=case if case.startswith('worker') else 'worker-fail',
                            JUDAS_EDITOR_WORKER=json.dumps(dict(owner='worker',argv=argv)))
            log = out/(name+'.log')
            with log.open('w') as stream:
                subprocess.run([build/'judas_editor', root/'projects/native_delivery/Delivery.judasproj'],
                               cwd=out, env=settings, stdout=stream, stderr=stream, timeout=45, check=True)
            text = log.read_text()
            assert 'worker and unchanged scene: PASS' in text and ': FAIL' not in text
            if case in ('invalid','large','stale'):
                assert 'Invalid worker message' in text
            if case == 'hang':
                assert 'Worker timed out' in text
            if case == 'crash':
                assert 'without a clean result' in text
            for pid in receipt.read_text().split():
                assert not Path('/proc',pid).exists(), pid
            print(name, 'passed', flush=True)


if __name__ == '__main__':
    if sys.argv[1] == 'child':
        child(*sys.argv[2:])
    else:
        main(*[Path(arg).resolve() for arg in sys.argv[1:]])
