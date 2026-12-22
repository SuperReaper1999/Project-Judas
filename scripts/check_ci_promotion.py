#!/usr/bin/env python3
"""Verify an exact main promotion using completed, same-repository native CI.

Routine CI is feedback, not release proof. Missing exact-candidate Linux
qualification fails explicitly; operator acceptance remains separate.
"""
import json
import os
import re
import subprocess
import sys

REQUIRED_STEPS = (
    'Verify exact candidate checkout',
    'Verify exact Alpha V2 dual-backend SDK',
    'Complete Linux qualification',
    'Vulkan release runtime and synchronization',
    'Source-hidden SDK authoring and relocated exports on both backends',
    'Pack qualified SDK and tracked source as immutable CI artifacts',
    'Upload exact Alpha V2 candidate',
)


def qualifies(run, jobs, repository, revision):
    if (run.get('head_sha') != revision or run.get('status') != 'completed' or run.get('conclusion') != 'success'
            or (run.get('head_repository') or {}).get('full_name') != repository
            or (run.get('head_branch') != 'Experimental' and
                (run.get('head_branch'), run.get('event')) != ('release/2.4', 'workflow_dispatch'))):
        return False
    workflow = run.get('path')
    if workflow != '.github/workflows/linux-release-candidate.yml' or run.get('event') not in ('push', 'workflow_dispatch'):
        return False
    if (len(jobs) != 1 or jobs[0].get('name') != 'linux'
            or jobs[0].get('status') != 'completed' or jobs[0].get('conclusion') != 'success'):
        return False
    successful = {step.get('name') for step in jobs[0].get('steps', [])
                  if step.get('status') == 'completed' and step.get('conclusion') == 'success'}
    # Previous Experimental receipts used the original checkout step name.
    if run.get('head_branch') == 'Experimental' and 'Verify exact Experimental checkout' in successful:
        successful.add(REQUIRED_STEPS[0])
    return all(step in successful for step in REQUIRED_STEPS)


def api(path):
    return json.loads(subprocess.check_output(['gh', 'api', path], text=True))


def main():
    repository = os.environ['GITHUB_REPOSITORY']
    revision = os.environ['GITHUB_SHA']
    if not re.fullmatch(r'[0-9a-f]{40}', revision):
        raise ValueError('Exact source revision required')
    for workflow in ('linux-release-candidate.yml',):
        runs = api(f'repos/{repository}/actions/workflows/{workflow}/runs'
                   f'?head_sha={revision}&status=success&per_page=100')['workflow_runs']
        for run in runs:
            jobs = api(f'repos/{repository}/actions/runs/{run["id"]}/jobs?per_page=100')['jobs']
            if qualifies(run, jobs, repository, revision):
                print(json.dumps({'passed': True, 'revision': revision,
                                  'proofRun': run['html_url'], 'humanAcceptance': False}))
                return
    raise ValueError('No completed native qualification for this exact candidate commit. '
                     'Complete exact-candidate Linux release qualification. '
                     'A skipped job, tooling-only pass or different commit is not proof.')


if __name__ == '__main__':
    try:
        main()
    except (KeyError, ValueError, OSError, subprocess.SubprocessError) as error:
        print(str(error), file=sys.stderr)
        sys.exit(1)
