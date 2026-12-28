"""Run against a native build or installed SDK, with a fresh output directory."""
from itertools import groupby
import json
import os
from pathlib import Path
import re
import subprocess
import sys
from palette import fixture, ROOT

build, out = (Path(arg).resolve() for arg in sys.argv[1:])
out.mkdir()
bundle = out/'context'
bundle.mkdir()
include = build/'share/judas/editor-plugin/v1/include' if (build/'SDK_MANIFEST.json').exists() else ROOT/'src/editor'
subprocess.run(['cc','-Wall','-Werror','-std=c11','-shared','-fPIC','-I',include,
                Path(__file__).with_name('ContextControls.c'),'-o',bundle/'plugin.so'],check=True)
(bundle/'plugin.json').write_text(json.dumps(dict(schema=1,id='context',version=1)))
env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
for api in ('opengl','vulkan'):
    a,b = [fixture(out/(api+suffix)) for suffix in ('A','B')]
    for key in ('CACHE','CONFIG','STATE','DATA'):
        env[f'XDG_{key}_HOME']=str(out/api/key)
    log = out/(api+'.log')
    with log.open('wb') as output:
        result = subprocess.run([build/'judas_editor',a],cwd=out,stdout=output,stderr=subprocess.STDOUT,
            timeout=90,env=dict(env,SDL_AUDIODRIVER='dummy',SDL_VIDEODRIVER='x11',JUDAS_GRAPHICS=api,
            JUDAS_EDITOR_AUTOTEST_PLUGIN='context',JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',
            JUDAS_EDITOR_AUTOTEST=str(out/(api+'-test')),JUDAS_CONTEXT_OTHER=str(b),
            JUDAS_EDITOR_PLUGINS=json.dumps([dict(id='context',path=str(bundle/'plugin.so'))])))
    text = log.read_text(errors='replace')
    assert result.returncode==0 and ': FAIL' not in text and 'context complete: PASS' in text,log
    assert ('renderer=Vulkan' in text)==(api=='vulkan')
    assert '[café]' in text and 'Play blocked' in text
    rows = re.findall(r'eligible (\d+) (\d+) (\d+)',text)
    groups = [(key,len(list(group))) for key,group in groupby(rows)]
    assert len(groups)==5 and len({key[0] for key,n in groups})==5,groups
    assert all(n>=2 and key[0]!='0' and key[2]=='3' for key,n in groups),groups
    assert groups[0][0][1]==groups[1][0][1]==groups[3][0][1],groups
    print(api,groups)
