"""Run a single benchmark on an active X11 desktop. Only address the child's own window."""
import ctypes as c
import json
from pathlib import Path
import re
import sys
import subprocess as sp
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
import workspace_storage


def check_size(folder):
    limit = json.loads(workspace_storage.POLICY.read_text())['capture_limit_bytes']
    if workspace_storage.usage(folder) >= limit:
        raise RuntimeError('whole-engine capture limit reached')


def query(*args):
    return sp.run(args, capture_output=True, text=True, timeout=3).stdout


def fullscreen(window):
    x = c.CDLL('libX11.so.6')
    x.XOpenDisplay.restype = c.c_void_p
    display = c.c_void_p(x.XOpenDisplay(None))
    if not display:
        raise RuntimeError('X11 required')
    try:
        root = x.XDefaultRootWindow(display)
        event = (c.c_long * 24)()
        event[0], event[3], event[4] = 33, display.value, window
        event[5] = x.XInternAtom(display, b'_NET_WM_STATE', 0)
        event[6], event[7] = 32, 1
        event[8] = x.XInternAtom(display, b'_NET_WM_STATE_FULLSCREEN', 0)
        x.XSendEvent(display, root, 0, 0x180000, c.byref(event))
        x.XFlush(display)
    finally:
        x.XCloseDisplay(display)


def run(cmd, directory, env, full, timeout=180):
    start = time.monotonic()
    window = None
    next_check = start
    # A long inspection receipt can straddle several stdout buffers. Keep the
    # renderer's stderr diagnostics out of those JSON lines.
    with (directory/'log').open('w') as log, (directory/'graphics').open('w') as graphics, \
            (directory/'activity').open('w') as activity:
        proc = sp.Popen(cmd, stdout=log, stderr=graphics, env=env)
        try:
            while proc.poll() is None:
                if time.monotonic() - start > timeout:
                    raise TimeoutError(cmd)
                if time.monotonic() >= next_check:
                    check_size(directory)
                    next_check = time.monotonic() + 2
                if not window:
                    clients = query('xprop', '-root', '_NET_CLIENT_LIST_STACKING')
                    for wid in reversed(re.findall('0x[0-9a-f]+', clients)):
                        if query('xprop', '-id', wid, '_NET_WM_PID').strip().endswith('= ' + str(proc.pid)):
                            window = wid
                            if full:
                                fullscreen(int(wid, 16))
                            break
                    time.sleep(.025)
                    continue
                active = query('xprop', '-root', '_NET_ACTIVE_WINDOW').strip().split()[-1]
                info = query('xwininfo', '-id', window)
                size = 'x'.join(re.findall(r'(?:Width|Height): (\d+)', info))
                try:
                    status = Path(f'/proc/{proc.pid}/status').read_text()
                except FileNotFoundError:
                    break
                peak = re.search(r'VmHWM:\s+(\d+)', status)
                print(time.monotonic_ns(), window, active, int('IsViewable' in info), size or '-',
                      int(peak[1])*1024 if peak else 0, file=activity)
                time.sleep(.045)
            check_size(directory)
            if proc.returncode:
                raise sp.CalledProcessError(proc.returncode, cmd)
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(5)
                except sp.TimeoutExpired:
                    proc.kill()
                    proc.wait()
