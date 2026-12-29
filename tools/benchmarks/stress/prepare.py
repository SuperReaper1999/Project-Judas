"""Build disposable, editable stress inputs without changing stock projects."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

import combined
import interior

ROOT = Path(__file__).resolve().parents[3]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def inventory(folder):
    files = {}
    for f in sorted(folder.rglob('*')):
        if f.is_symlink():
            raise ValueError(f'unpinned project link: {f}')
        if f.is_file():
            files[str(f.relative_to(folder))] = sha(f)
    return files


def observers(folder, count, actors):
    (folder/'Assets').mkdir(parents=True)
    (folder/'Scenes').mkdir()
    project = folder/'Crowd.judasproj'
    identity = hashlib.sha256(f'Market/{count}/{actors}'.encode()).hexdigest()
    project.write_text(f'''JudasProject 1
name "Market Courtyard"
startup-scene "Scenes/main.judas"
assets-dir "Assets"
scenes-dir "Scenes"
saves-dir "Saves"
save-identity "{identity}"
''')
    script = folder/'Assets/observers.js'
    shutil.copyfile(Path(__file__).with_name(script.name), script)
    asset = sha(script)[:32]
    script.with_suffix('.js.judasmeta').write_text(
        f'JudasAssetMeta 1\nid "{asset}"\ntype script\nsource ""\n')
    scene = '''JudasScene 3
settings
 name "Market Courtyard"
 world-origin 0 0 0
 sun-direction -0.3 0.8 0.5
 sun-color 1 0.94 0.82
 ambient 0.35 0.4 0.43
 background-color 0.48 0.66 0.76
 fidelity-policy none
 next-id 2000
end
object 1 "Plaza"
 position 0 -0.2 0
 rotation 1 0 0 0
 scale 1 1 1
 render box
 render.radius 0.5
 render.alpha 1
 render.secondary-color 1 1 1
 render.secondary-alpha 1
 render.mesh-asset ""
 render.texture-asset ""
 render.half-extents 11 0.2 11
 render.color 0.33 0.4 0.36
end
'''
    for i in range(count):
        scene += f'''object {10+i} "Resident {i}"
 position {(i%16-7.5)*1.1} 0.8 {(i//16-7.5)*1.1}
 rotation 1 0 0 0
 scale 1 1 1
 render box
 render.radius 0.5
 render.alpha 1
 render.secondary-color 1 1 1
 render.secondary-alpha 1
 render.mesh-asset ""
 render.texture-asset ""
 render.half-extents 0.23 0.8 0.23
 render.color {0.2+i%7*.1} {0.3+i%5*.1} {0.25+i%6*.1}
 body kinematic box
 body.radius 0.5
 body.mass 1
 body.friction 0.8
 body.restitution 0.05
 body.initial-velocity 0 0 0
 body.managed false
 body.compound-count 0
 body.half-extents 0.23 0.8 0.23
'''
        if i < actors:
            scene += f''' scripts 1
 script.0.id 1
 script.0.asset "{asset}"
 script.0.enabled true
 script.0.properties "{{}}"
'''
        scene += 'end\n'
    (folder/'Scenes/main.judas').write_text(scene)
    return project


def arcade_projects(out, active):
    family = 'active' if active else 'arcade'
    projects = {}
    arcade = ROOT/'projects/physics_stress_lab'
    # One set of unmodified assets and scenes for all three stock tiers.
    for name in ['Assets', 'Scenes']:
        shutil.copytree(arcade/name, out/family/name)
    if active:
        # An M pulse runs the real mechanisms. The separate sustained tier
        # also wakes the loose cargo in 24 groups, without disabling sleep.
        path = out/family/'Assets/scripts/lab.js'
        source = path.read_text()
        hook = 'this.state.time+=dt;'
        if source.count(hook) != 1:
            raise ValueError('unexpected Physics Stress Lab controller')
        path.write_text(source.replace(hook, hook+'''
  const tick=Math.round(this.state.time*60);
  for(let i=tick%24;i<this.loose.length;i+=24)
   this.loose[i].applyImpulse({x:(i%2 ? .16 : -.16),y:3,z:0});'''))
    template = json.loads((arcade/'physics_stress_lab.judasproj').read_text())
    for n in [128, 512, 1024]:
        template['data']['startupScene'] = f'Scenes/room{n}.judas'
        project = out/family/f'{family}-{n}.judasproj'
        project.write_text(json.dumps(template, indent=2))
        projects[project.stem] = project
    return projects


def mill(spec, full):
    # C requests full detail. Ask for the long ledger only in the frame tail.
    keys = ([(0, 'C')] if full else []) + [(184, 'F')]
    sequence = [dict(time=(t+edge)/60, control='key:'+key, value=1-edge)
                for t, key in keys for edge in (0, 1)]
    return dict(spec, pulse=False, track=301, sequence=sequence)


def prepare(out, frozen, freight=None):
    manifest = json.loads((frozen/'WORKLOADS.json').read_text())
    files = manifest['files']
    if hashlib.sha256(json.dumps(files, sort_keys=True).encode()).hexdigest() != manifest['workload_sha256']:
        raise ValueError('frozen workload manifest digest differs')
    for name in ['combined', 'developer_lab']:
        prefix = name+'/'
        expected = {p[len(prefix):]: v for p, v in files.items() if p.startswith(prefix)}
        if not expected or inventory(frozen/name) != expected:
            raise ValueError(f'{name} missing or changed. Restore frozen inputs first.')
    out.mkdir(parents=True)
    projects = interior.prepare(out/'depot', ROOT)
    projects.update(combined.prepare(out/'market', ROOT, frozen/'combined'))
    if freight:
        projects['freight'] = freight/'Freight.judasproj'
        if not projects['freight'].is_file():
            raise ValueError('provide the output directory of prepare_distant_groups.py')
    projects['combined'] = frozen/'combined/terrain_v2_workshop.judasproj'
    projects['light'] = frozen/'developer_lab/developer_lab.judasproj'
    subprocess.run([sys.executable, '-B', ROOT/'tests/living_world/mill/prepare.py', out/'mill'],
                   cwd=ROOT, check=True)
    projects['mill'] = out/'mill/Community.judasproj'
    projects['lucifer'] = ROOT/'projects/lucifer_workshop/Lucifer_Workshop.judasproj'
    projects.update(arcade_projects(out, False))
    projects.update(arcade_projects(out, True))
    for count, actors in [(16,16), (64,64), (256,128)]:
        name = f'observers-{actors}'
        projects[name] = observers(out/name, count, actors)
    cases = {}
    for name, project in projects.items():
        track = {'shell-physics':248, 'shell-both':248, 'shell-lights':100, 'shell-direct':100,
                 'lucifer':500, 'all-typical':4000, 'all-heavy':4000}.get(name)
        if name.startswith('arcade-'):
            track = 1004
        if name.startswith('active-'):
            track = 5000
        if name.startswith('observers-'):
            track = 10
        spec = dict(project=str(project), track=track, files=inventory(project.parent))
        if name == 'mill':
            cases['mill-scheduled'] = mill(spec, False)
            cases['mill-detailed'] = mill(spec, True)
            continue
        if name.startswith('shell-'):
            cases[name+'-rest'] = dict(spec, pulse=False)
        cases[name] = dict(spec, pulse=name.startswith(('shell-', 'arcade-', 'active-')))
    (out/'cases.json').write_text(json.dumps(cases, indent=2, sort_keys=True)+'\n')
    print(', '.join(sorted(cases)))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('destination', type=Path)
    parser.add_argument('workloads', type=Path, help='prepared workloads including combined')
    parser.add_argument('--freight', type=Path, help='existing dense exterior from prepare_distant_groups.py')
    args = parser.parse_args()
    prepare(args.destination.resolve(), args.workloads.resolve(), args.freight and args.freight.resolve())
