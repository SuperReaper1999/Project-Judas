"""Exercise one external project author, with disposable projects and fresh editor processes."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
TEXTURE = '90f012428aa76e581fea5669b52d3c83'
SCENE = """JudasScene 3
settings
  name "New document"
  world-origin 0 0 0
  sun-direction 0.4 0.7 0.35
  sun-color 1 0.98 0.92
  ambient 0.16 0.17 0.19
  fidelity-policy none
  next-id 4
end

object 3 "Floor"
  position 0 -0.1 0
  rotation 1 0 0 0
  scale 1 1 1
  render box
  render.half-extents 3 0.1 2
  render.radius 0.5
  render.color 0.8 0.8 0.8
  render.alpha 1
  render.secondary-color 0.8 0.8 0.8
  render.secondary-alpha 1
  render.mesh-asset ""
  render.texture-asset ""
end

"""


def fixture(path):
    assets = path/'Assets'
    assets.mkdir(parents=True)
    (path/'Scenes').mkdir()
    for name in ('start','review'):
        (path/'Scenes'/(name+'.judas')).write_text(SCENE)
    for ext in ('','.judasmeta'):
        shutil.copy(ROOT/'projects/renderer_v2_lab/Assets/textures'/('checker.png'+ext),assets)
    project = path/'Palette.judasproj'
    project.write_text('JudasProject 1\nname "Palette Fixture"\nstartup-scene "Scenes/start.judas"\n'
                       'export-asset-policy "closure"\nassets-dir "Assets"\nscenes-dir "Scenes"\nsaves-dir "Saves"\n')
    return project


def main(build,out):
    out.mkdir()
    kit = build/'share/judas/editor-plugin/v1'
    if not (build/'SDK_MANIFEST.json').exists():
        sys.path.insert(0,str(ROOT/'tools'))
        import package_sdk
        kit = out/'share/judas/editor-plugin/v1'
        spec = json.loads((ROOT/'packaging/sdk-inventory.json').read_text())
        for name, source in package_sdk.editor_plugin_files(spec).items():
            dest = out/name
            dest.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(ROOT/source,dest)
    bundle = out/'palette'
    bundle.mkdir()
    for source, target in [(kit/'examples/Palette.c',bundle/'plugin.so'),
                           (Path(__file__).with_name('PaletteControls.c'),out/'controls.so')]:
        subprocess.run(['cc','-Wall','-Werror','-std=c11','-shared','-fPIC','-I',kit/'include',source,'-o',target],check=True)
    (bundle/'plugin.json').write_text(json.dumps(dict(schema=1,id='palette',version=1)))
    panels = subprocess.check_output([sys.executable,'-B',kit/'bundle.py',bundle],text=True).strip()
    env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy',SDL_VIDEODRIVER='x11',JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1')
    for key in ('CACHE','CONFIG','STATE','DATA'):
        env[f'XDG_{key}_HOME']=str(out/key)

    def run(label,command,**flags):
        path = out/(api+'-'+label+'.log')
        with path.open('wb') as log:
            p = subprocess.run(command,cwd=project.parent,env=dict(env,JUDAS_GRAPHICS=api,**flags),
                               stdout=log,stderr=subprocess.STDOUT,timeout=150)
        text = path.read_text(errors='replace')
        assert not p.returncode and 'FAIL' not in text,path
        return text

    def editor(mode,**flags):
        text = run(mode,[build/'judas_editor',project],JUDAS_EDITOR_AUTOTEST_PLUGIN=mode,
                   JUDAS_EDITOR_AUTOTEST=str(out/(api+'-'+mode)),**flags)
        assert ('renderer=Vulkan' in text)==(api=='vulkan')
        return text

    for api in ('opengl','vulkan'):
        project = fixture(out/(api+'-negative'))
        before = {p:p.read_bytes() for p in project.parent.rglob('*') if p.is_file()}
        text = editor('palette-controls',JUDAS_EDITOR_PLUGIN=str(out/'controls.so'),PALETTE_CONTROL_FIXTURE='1')
        assert 'project conflict controls passed' in text and 'asset refusals keep documents clean: PASS' in text
        for p,source in before.items():
            assert p.read_bytes()==source+(b'\n' if p.suffix!='.judas' else b'')
        assets = project.parent/'Assets'
        assert not list((assets/'Occupied').iterdir()) and not (assets/'Rejected').exists()
        assert not (project.parent/'escape').exists() and not list(project.parent.glob('.judas-material-*'))
        project = fixture(out/api)
        text = editor('palette',JUDAS_EDITOR_PLUGINS=panels)
        assert 'explicit document saves after unload: PASS' in text
        swatch = project.parent/'Assets/Swatch/texture.png'
        assert swatch.read_bytes()==(project.parent/'Assets/checker.png').read_bytes()
        clone = re.search(r'id "([a-f0-9]{32})"',Path(str(swatch)+'.judasmeta').read_text())[1]
        ids = []
        for name in ('Lagoon','Copper'):
            mat = project.parent/'Assets'/name/'material.judasmat'
            ids.append(re.search(r'id "([a-f0-9]{32})"',Path(str(mat)+'.judasmeta').read_text())[1])
            assert clone in mat.read_text()
        assert len(set(ids+[TEXTURE,clone]))==4 and ids[1] in (project.parent/'Scenes/review.judas').read_text()
        assert 'cold material and project without plugin: PASS' in editor('palette-cold')
        print(api,'cold IDs',ids,flush=True)
        run('export',[build/'judas_export','--native',project,out/'cooked'])
        game=out/'relocated'
        (out/'cooked').rename(game)
        trace=out/'play.txt'
        trace.write_text('FRAMES 30\nFRAME_SECONDS 0.016666667\nENTITY 3\n')
        log=run('player',[game/'judas'],JUDAS_TEST_SCRIPT=str(trace))
        assert '\n29,' in log
        shutil.rmtree(game)
        print(api,'relocated player passed',flush=True)


if __name__=='__main__':
    main(*(Path(x).resolve() for x in sys.argv[1:]))
