"""Run a bounded Linux desktop stress sequence on the existing whole-engine player."""
import argparse
import gzip
import json
import os
from pathlib import Path
import shutil
import statistics
import tempfile
from contextlib import contextmanager

from PIL import Image, ImageStat

import desktop
from prepare import inventory, sha


@contextmanager
def scratch_directory(directory):
    # Preserve incomplete evidence when the player or a budget check fails.
    temporary = Path(tempfile.mkdtemp(dir=directory))
    yield temporary
    desktop.check_size(directory)
    shutil.rmtree(temporary)


def capture(binary, name, spec, directory, api, height, profile, realtime, images, state):
    project = Path(spec['project'])
    if inventory(project.parent) != spec['files']:
        raise ValueError(f'changed project inputs: {project}')
    width = {720:1280, 1080:1920}[height]
    directory.mkdir(parents=True)
    env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    for k in ('DATA','CACHE','CONFIG','STATE'):
        env[f'XDG_{k}_HOME'] = str(state/k)
    env.update(SDL_AUDIODRIVER='dummy', SDL_VIDEODRIVER='x11',
               JUDAS_WINDOW_SIZE=f'{width}x{height}', JUDAS_GL_PROFILE='modern',
               JUDAS_GRAPHICS=api, JUDAS_PROFILE_SCRIPTS='0', JUDAS_PROFILE_DEPTH='4',
               JUDAS_VULKAN_TRACE='1' if profile else '0')
    with scratch_directory(directory) as scratch:
        raw = Path(scratch)/'raw'
        cmd = [str(binary), '--project', str(project), '--out', str(raw),
               '--shadow-budget', '4', '--frames', '192', '--warmup', '119',
               '--observe-work' if realtime else '--fixed-replay']
        if realtime:
            cmd += ['--warmup-seconds', '3.2']
        if 'sequence' in spec:
            if realtime:
                raise ValueError('frame-aligned inspection requires fixed replay')
            (directory/'sequence.json').write_text(json.dumps(spec['sequence']))
            cmd += ['--sequence', str(directory/'sequence.json')]
        if spec['pulse']:
            cmd += ['--pulse', 'key:M']
        if spec['track']:
            cmd += ['--track-object', str(spec['track'])]
        if not profile:
            cmd.append('--no-profile')
        meta = dict(case=name, api=api, height=height, profile=profile, realtime=realtime,
                    player_sha256=sha(binary), command=cmd, images={})
        (directory/'capture.json').write_text(json.dumps(meta, indent=2))
        desktop.run(cmd, directory, env, height == 1080)
        for path in [raw/'run.json', raw/'startup.json']:
            shutil.copyfile(path, directory/path.name)
        for stream in ['frames.jsonl', 'gpu.jsonl'] if profile else ['frames.jsonl']:
            with gzip.open(directory/(stream+'.gz'), 'wb', compresslevel=4) as output:
                with (raw/stream).open('rb') as src:
                    shutil.copyfileobj(src, output)
        for image in ['workload.png', 'workload-end.png']:
            path = raw/image
            with Image.open(path) as im:
                stats = ImageStat.Stat(im.convert('RGB'))
                meta['images'][image] = dict(size=im.size, mean=stats.mean, stddev=stats.stddev,
                                             sha256=sha(path))
            if images:
                shutil.copyfile(path, directory/image)
        (directory/'capture.json').write_text(json.dumps(meta, indent=2)+'\n')
        frames = [json.loads(l) for l in (raw/'frames.jsonl').read_text().splitlines()][:180]
        print(directory.name, round(statistics.median(r['interval_ms'] for r in frames), 3),
              'ms, awaiting checks', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('inputs', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('cases', nargs='+')
    parser.add_argument('--binary', type=Path, default=Path('build/native/judas_whole_engine_benchmark'))
    parser.add_argument('--api', choices=['opengl','vulkan'])
    parser.add_argument('--height', type=int, choices=[720,1080])
    parser.add_argument('--mode', choices=['profile','wall','both'], default='both')
    parser.add_argument('--images', action='store_true', help='keep every before and after image')
    parser.add_argument('--realtime', action='store_true', help='use default elapsed-time accumulator')
    args = parser.parse_args()
    desktop.workspace_storage.check()
    cases = json.loads((args.inputs/'cases.json').read_text())
    keys = list(cases) if args.cases == ['*'] else args.cases
    if set(keys)-cases.keys():
        parser.error('unknown cases: '+str(set(keys)-cases.keys()))
    for height in [args.height] if args.height else [720,1080]:
        for api in [args.api] if args.api else ['opengl','vulkan']:
            for name in keys:
                for mode in ('wall', 'profile') if args.mode == 'both' else [args.mode]:
                    directory = args.out.resolve()/f'{name}-{api}-{height}-{mode}'
                    print('Starting', directory.name, flush=True)
                    capture(args.binary.resolve(), name, cases[name], directory, api, height,
                            mode == 'profile', args.realtime,
                            args.images or (api, height, mode) == ('vulkan',720,'wall'),
                            args.out.resolve()/'state')


if __name__ == '__main__':
    main()
