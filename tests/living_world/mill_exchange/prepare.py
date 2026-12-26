"""Place two neighbouring exchange berths at the western edge of Central Mill."""
from pathlib import Path
import hashlib
import re
import shutil
import subprocess
import sys

here = Path(__file__).resolve().parent
out = Path(sys.argv[1])
subprocess.run([sys.executable,'-B',here.parent/'mill_gate/prepare.py',out],check=True)
assets = out/'Assets'
(assets/'game.js').rename(assets/'gate.js')
meta = (assets/'game.js.judasmeta').read_text()
module_id = hashlib.sha256(b'Judas Mill Exchange field gate').hexdigest()[:32]
(assets/'gate.js.judasmeta').write_text(re.sub(r'^id ".*"$',f'id "{module_id}"',meta,flags=re.M))
shutil.copyfile(here/'game.js', assets/'game.js')
project = out/'Community.judasproj'
identity = hashlib.sha256(b'Judas Mill Exchange P15').hexdigest()
project.write_text(re.sub(r'^save-identity ".*"$',f'save-identity "{identity}"',
    project.read_text().replace('Eastern Field Gate','Mill Exchange').replace('raise_hunger','dispute_terms').replace('pause','follow_delivery'),flags=re.M))
scene = out/'Scenes/main.judas'
text = scene.read_text()
pad = re.search(r'^object 203 .*?^end$',text,re.M|re.S)[0]
for key,name,x,y,z,w,h,d,rgb in [
    (8101,'West delivery berth',55,.025,-8,.48,.025,.55,'.89 .60 .25'),
    (8102,'Central collection berth',56.3,.025,-8,.48,.025,.55,'.26 .62 .58'),
    (8103,'Exchange counter',55.65,.5,-9.15,1.65,.50,.24,'.54 .32 .17'),
    (8104,'Exchange canopy',55.65,2,-9.15,1.8,.12,.65,'.24 .51 .48'),
    (8105,'Canopy post',54.2,1.4,-9.15,.075,.62,.075,'.42 .30 .18'),
    (8106,'Canopy post',57.1,1.4,-9.15,.075,.62,.075,'.42 .30 .18'),
    (8107,'Central mill footpath',23.5,.006,-8,32.5,.006,.58,'.65 .58 .43'),
    (8108,'West hedgerow',11,.38,-9.7,2.6,.38,.38,'.26 .38 .18'),
    (8109,'Meadow hedgerow',27,.42,-9.6,3.5,.42,.4,'.30 .43 .20'),
    (8110,'Central hedgerow',41,.36,-9.8,2,.36,.38,'.29 .41 .17')]:
    copy=re.sub(r'^object .*',f'object {key} "{name}"',pad,count=1)
    for field,value in [('position',f'{x} {y} {z}'),('render.half-extents',f'{w} {h} {d}'),('render.color',rgb)]:
        copy=re.sub('^'+re.escape(field)+' .*',field+' '+value,copy,flags=re.M)
    text+='\n'+copy+'\n'
scene.write_text(text)
