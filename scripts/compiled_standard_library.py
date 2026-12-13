"""Compare reflected script library entries without certifying their behavior."""
import argparse
import json
from pathlib import Path
import subprocess


def index(rows):
    entries = {}
    for key, kind, flags, name, arity in rows:
        if key in entries:
            raise ValueError(f'duplicate reflected entry {key}')
        entries[key] = dict(kind=kind, flags=flags, name=name, arity=arity)
    if not entries:
        raise ValueError('no reflected entries')
    return entries


def compare(data):
    reference, compiled = (index(data[k]) for k in ('reference', 'compiled'))
    common = reference.keys() & compiled.keys()
    if not common:
        raise ValueError('no shared script library entries')
    differences = {}
    for key in sorted(common):
        mismatch = {field: [reference[key][field], compiled[key][field]]
                    for field in reference[key] if reference[key][field] != compiled[key][field]}
        if mismatch:
            differences[key] = mismatch
    return dict(reference=len(reference), compiled=len(compiled), common=len(common),
                reference_only=sorted(reference.keys() - compiled.keys()),
                compiled_only=sorted(compiled.keys() - reference.keys()),
                differences=differences)


def deferred(key):
    """APIs requiring dynamic evaluation, a job queue or GC callbacks."""
    if key in ('eval', 'queueMicrotask', 'Array.fromAsync'):
        return True
    return any(key == root or key.startswith((root + '.', root + '['))
               for root in ('Promise', 'AsyncDisposableStack', 'FinalizationRegistry'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('check', type=Path, help='judas_compiled_check executable')
    parser.add_argument('--report', type=Path, help='save machine-readable gaps and descriptor differences')
    parser.add_argument('--require-synchronous', action='store_true',
                        help='fail on missing entries outside the documented deferred APIs')
    args = parser.parse_args()
    output = subprocess.check_output([args.check.resolve(), '--surface'], timeout=60)
    report = compare(json.loads(output))
    if args.report:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(f"Library entries shared {report['common']}, QuickJS only {len(report['reference_only'])}, "
          f"compiled only {len(report['compiled_only'])}")
    print('Descriptor differences', len(report['differences']))
    failures = 0
    for key, diff in report['differences'].items():
        print(f'FAIL {key} [QuickJS, compiled] {diff}')
        failures += 1
    if args.require_synchronous:
        for key in report['reference_only']:
            if not deferred(key):
                print(f'FAIL missing compiled library entry {key}')
                failures += 1
    if failures:
        raise SystemExit(f'{failures} mismatched library entries')
    print('PASS shared kinds, property flags, function names and parameter counts')


if __name__ == '__main__':
    main()
