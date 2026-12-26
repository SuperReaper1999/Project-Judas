#!/usr/bin/env python3
"""Bound repository-local generated storage. Never delete or rotate unknown data."""
import argparse
from functools import cache
import hashlib
import json
import os
from pathlib import Path
from types import ModuleType

ROOT = Path(__file__).resolve().parents[1]
POLICY = ROOT / 'tools/storage-policy.json'
BUNDLED_CORE = ROOT / 'third_party/agent_storage_guard/agent_storage_guard.py'
CORE_SHA256 = 'bd1959c71044c3c7c19ae2a463d284545a0cb511427d810db7d84a3ca2130fed'


@cache
def _guard():
    """Load only the reviewed developer tool. A missing or different copy stops the job."""
    if 'AGENT_STORAGE_GUARD_PATH' in os.environ:
        location = Path(os.environ['AGENT_STORAGE_GUARD_PATH'])
    else:
        shared = Path.home() / '.local/share/agent-storage-guard/agent_storage_guard.py'
        # A broken install is an error. Only clean machines select the source dependency.
        location = shared if os.path.lexists(shared) else BUNDLED_CORE
    if not location.is_absolute() or not location.is_file():
        raise ValueError(f'AgentStorageGuard required at {location}. See docs/WORKSPACE_STORAGE.md')
    source = location.read_bytes()
    if hashlib.sha256(source).hexdigest() != CORE_SHA256:
        raise ValueError(f'AgentStorageGuard source mismatch at {location}. See docs/WORKSPACE_STORAGE.md')
    # Execute the bytes just checked, never a stale bytecode cache or a module from the project.
    core = ModuleType('agent_storage_guard')
    core.__file__ = str(location)
    exec(compile(source, str(location), 'exec'), core.__dict__)
    return core


def usage(path):
    return _guard().usage(path)


def check(root=ROOT, policy=None):
    core = _guard()
    installed = policy is None
    if policy is None:
        policy = json.loads(POLICY.read_text(), object_pairs_hook=core.unique_object)
    if not isinstance(policy, dict):
        raise ValueError('Invalid Judas storage policy')
    limits = policy.get('directory_limits_bytes')
    total = policy.get('total_limit_bytes')
    roots = {'.cache', 'build'}
    if (not isinstance(limits, dict) or not limits or not set(limits) <= roots
            or (installed and set(limits) != roots)
            or any(type(n) is not int or n <= 0 for n in [*limits.values(), total])):
        raise ValueError('Expected positive byte budgets for .cache, build and the combined total')
    settings = core.parse_policy({'directories': limits, 'total_limit': total,
                                  'hardlink_scope': 'directory'})
    report = core.snapshot(Path(root).resolve(), settings)
    if report['violations']:
        raise ValueError('; '.join(report['violations']) + '; stop and review owned outputs; nothing was deleted')
    return {name: {'allocated_bytes': info['used_bytes'], 'limit_bytes': info['limit_bytes']}
            for name, info in report['directories'].items()}


def stop(process):
    _guard().stop_group(process, grace=5)


def run(command, root=ROOT, interval=5):
    return _guard().supervise(command, lambda: check(root), interval, cwd=root, grace=5)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['check', 'run'])
    parser.add_argument('command', nargs=argparse.REMAINDER)
    args = parser.parse_args()
    try:
        if args.action == 'check':
            print(json.dumps(check(), indent=2))
            return 0
        command = args.command[1:] if args.command[:1] == ['--'] else args.command
        if not command:
            parser.error('run requires a command after --')
        return run(command)
    except (OSError, ValueError, KeyboardInterrupt) as error:
        print(f'Storage guard stopped: {error}', flush=True)
        return 2


if __name__ == '__main__':
    raise SystemExit(main())
