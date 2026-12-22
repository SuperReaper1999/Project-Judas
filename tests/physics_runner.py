"""Protocol controls for a desktop build or a relocated Linux SDK."""
from pathlib import Path
import subprocess
import sys

runner = Path(sys.argv[1]).resolve() / 'judas_physics_runner'
reset = 'reset 42 2 .5 3 4 .1 .1 6 600 60'


def run(*commands):
    p = subprocess.run([runner, '--axis-v1'], text=True, timeout=15, check=True,
                       input='\n'.join((*commands, 'close', '')), capture_output=True)
    hello, *rows, end = p.stdout.splitlines()
    assert hello == 'axis-v1 120' and end == 'closed' and len(rows) == len(commands)
    return rows


trace = [reset] + [f'step {i*6} {(-1)**i * .5}' for i in range(100)]
fresh = run(*trace)
assert fresh[-1].endswith(' timeout')
assert run(reset, 'step 0 1', *trace)[2:] == fresh == run(*trace)
assert run(reset.replace('42', '43'))[0] != fresh[0]
assert run('step 0 1', reset, 'reset -1 2 .5 3 4 .1 .1 6 600 60', 'step 0 nan',
           'step 0 inf', 'step 0.5', 'step 0 1 extra', 'step 6 1', 'step 0 .5') == [
    'error inactive', fresh[0], 'error settings', 'error action', 'error action',
    'error action', 'error action', 'error tick', fresh[1]]
assert run(reset, 'step 0 90') == run(reset, 'step 0 1')
assert run(reset, 'step 0 -90') == run(reset, 'step 0 -1')
assert run('reset 1 1 .5 3 4 3 1 6 5 4', 'step 0 0', 'step 4 1')[1:] == [
    run('reset 1 1 .5 3 4 3 1 1 5 4', *[f'step {i} 0' for i in range(4)])[-1], 'error inactive']
assert run('reset 1 1 .5 3 4 3 1 6 5 4', 'step 0 0')[-1].endswith(' settled')
assert run('reset 1 1 .5 1 100 0 0 120 600 60', 'step 0 1')[-1].endswith(' boundary')
assert subprocess.run([runner, '--axis-v1'], input=b'x'*257+b'\n', capture_output=True,
                      timeout=5).returncode == 2
print('PASS fresh/reset, 600 ticks, replay, bounds, nonfinite, stale, terminal and close')
