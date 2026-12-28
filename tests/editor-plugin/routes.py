"""Exercise the Routes public consumer, with disposable projects and fresh editor processes."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
from palette import SCENE


def fixture(path):
    assets=path/'Assets'
    assets.mkdir(parents=True)
    (path/'Scenes').mkdir()
    project=path/'Routes.judasproj'
    project.write_text("""JudasProject 1
name "Routes Fixture"
startup-scene "Scenes/main.judas"
export-asset-policy "closure"
assets-dir "Assets"
scenes-dir "Scenes"
saves-dir "Saves"
""")
    floor=SCENE.replace('next-id 4','next-id 5').replace('3 0.1 2','8 0.1 8')
    (path/'Scenes/main.judas').write_text(floor.rstrip()[:-3]+"""  body static box
  body.half-extents 8 0.1 8
  body.radius 1
  body.mass 1
  body.initial-velocity 0 0 0
  body.managed false
  body.compound-count 0
  body.friction 0.75
  body.restitution 0
end
object 4 "Walkable"
  position 0 0 0
  rotation 1 0 0 0
  scale 1 1 1
  nav.surface.enabled "1"
  nav.surface.includeDynamic "0"
  nav.surface.profile "0"
  nav.surface.sources "18446744073709551615"
  nav.surface.cellSize "0.2"
  nav.surface.cellHeight "0.1"
  nav.surface.simplification "1.3"
  nav.surface.tileSize "32"
  nav.surface.asset ""
  nav.surface.halfExtents "10 4 10"
  nav.surface.minRegion "1"
  scripts 1
  script.0.id 1
  script.0.asset "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
  script.0.enabled true
  script.0.properties "{}"
end
""")
    (assets/'probe.js').write_text("""import {navigation,console} from 'judas';
export default class {
 constructor(){this.frames=0;}
 fixedUpdate(dt){
   this.frames++;
   if(this.frames===10){
     const path=navigation.path({x:-4,y:0,z:0},{x:4,y:0,z:0});
     console.log('ROUTE '+path.status);
   }
 }
}
""")
    (assets/'probe.js.judasmeta').write_text("""JudasAssetMeta 1
id "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
type script
source ""
""")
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
    bundle = out/'routes'
    bundle.mkdir()
    source,target=kit/'examples/Routes.c',bundle/'plugin.so'
    subprocess.run(['cc','-Wall','-Werror','-std=c11','-shared','-fPIC','-I',kit/'include',source,'-o',target],check=True)
    (bundle/'plugin.json').write_text(json.dumps(dict(schema=1,id='routes',version=1)))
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
        project=fixture(out/api)
        subprocess.run([build/'judas_scene_author','--validate','scene',project.parent/'Scenes/main.judas'],check=True)
        text=editor('routes',JUDAS_EDITOR_PLUGINS=panels)
        assert 'redo and save navigation: PASS' in text
        products=list((project.parent/'Assets').rglob('*.judasnav'))
        assert len(products)==1 and products[0].read_bytes().startswith(b'JudasNav1')
        assert 'route Stop clean: PASS' in editor('routes-cold')
        print(api,'check, cancel, reload, stale result, bind, Undo/Redo, cold Play passed',flush=True)
        run('export',[build/'judas_export','--native',project,out/'cooked'])
        game=out/'relocated'
        (out/'cooked').rename(game)
        trace=out/'play.txt'
        trace.write_text('FRAMES 40\nFRAME_SECONDS 0.016666667\n')
        log=run('player',[game/'judas'],JUDAS_TEST_SCRIPT=str(trace))
        assert 'ROUTE complete' in log,log[-600:]
        shutil.rmtree(game)
        print(api,'relocated player passed',flush=True)


if __name__=='__main__':
    main(*(Path(x).resolve() for x in sys.argv[1:]))
