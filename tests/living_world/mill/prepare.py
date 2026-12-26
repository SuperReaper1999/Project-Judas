"""Generate three mill hamlets, each with two independent Harvest Pact pairs."""
import hashlib
import re
import shutil
import subprocess
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
out = Path(sys.argv[1])
subprocess.run([sys.executable, '-B', here.parent/'population/prepare.py', out], check=True)
assets = out/'Assets'
# The P12 controller supplies the existing native-agent setup, candidates and disposal.
(assets/'game.js').rename(assets/'survey.js')
meta = (assets/'game.js.judasmeta').read_text()
(assets/'survey.js.judasmeta').write_text(meta.replace(re.search(r'id "([^"]+)"', meta)[1],
    hashlib.sha256(b'Judas Mill Survey base module').hexdigest()[:32]))
shutil.copyfile(here/'game.js', assets/'game.js')
project = out/'Community.judasproj'
project.write_text(re.sub(r'^save-identity ".*"$', 'save-identity "'+hashlib.sha256(b'Judas Mill Survey P13').hexdigest()+'"',
    project.read_text().replace('Valley Survey','Mill Survey').replace('editor-2d "true"','editor-2d "false"'), flags=re.M))
scene = out/'Scenes/main.judas'
old = scene.read_text()
blocks = {int(b.split()[1]): b for b in re.findall(r'^object .*?^end$', old, re.M|re.S)}
text = [old.split('object 1 ')[0].replace('next-id 3000','next-id 9000').replace('sun-enabled false','sun-enabled true')
        .replace('0.047 0.071 0.082','0.43 0.63 0.75').replace('Little Haven - Utility AI Workshop','Mill Survey'),
        blocks[1], blocks[2]]
def obj(id_, name, xyz, fields, parent=None):
    pose = 'position %g %g %g\nrotation 1 0 0 0\nscale 1 1 1' % xyz
    text.append(f'object {id_} "{name}"\n'+pose+'\n'+(f'parent {parent}\n' if parent else '')+fields+'\nend')

def box(id_, name, xyz, extents, rgb, extra='', parent=None):
    obj(id_,name,xyz,'render box\nrender.half-extents %g %g %g\nrender.color %g %g %g\n'%(extents+rgb)+
        'render.radius .5\nrender.alpha 1\nrender.secondary-color .8 .8 .8\nrender.secondary-alpha 1\nrender.mesh-asset ""\nrender.texture-asset ""\n'+extra,parent)

obj(3,'Downward gravity',(0,0,0),'gravity uniform 9.81\ngravity.region sphere 1000')
box(4,'Meadow',(72,-.21,0),(97,.21,22),(.26,.44,.25),'body static box\nbody.half-extents 97 .21 22\nbody.radius .5\nbody.mass 1\nbody.friction .6\nbody.restitution 0\nbody.initial-velocity 0 0 0\nbody.managed false\nbody.compound-count 0')
motor = '''motor.enabled true
motor.radius 0.26
motor.halfHeight 0.48
motor.offset 0 0 0
motor.stepHeight 0.25
motor.supportDistance 0.15
motor.skin 0.02
motor.maxSlopeDegrees 45
motor.gravityScale 1
motor.reorientationDegreesPerSecond 120
motor.interactionMass 60
motor.maxPushImpulse 12
motor.collisionLayer 0
motor.collisionMask 18446744073709551615
motor.requiredTags 0
motor.excludedTags 0'''
for i in range(6):
    base=i*1000
    x=(i%3)*72
    z=-5 if i<3 else 5
    # Separation between pairs and stalls is wider than either capsule.
    for n in [101,103,202,203,204,301,302]:
        p=re.search(r'position (\S+) (\S+) (\S+)',blocks[n])
        xx=x+float(p[1])
        zz=z+float(p[2])
        if n<300:
            colours={101:(.8,.52,.24),103:(.33,.22,.1),202:(.32,.53,.65),203:(.68,.46,.23),204:(.26,.56,.55)}
            box(base+n,'Work station '+str(n),(xx,.015,zz),(.58,.015,.6),colours[n])
        else:
            person='Grower' if n==301 else 'Trader'
            box(base+n,person,(xx,.76,zz),(.21,.35,.15),(.71,.32,.16) if n==301 else (.14,.38,.60),motor)
            for part,offset,size,colour in [
                (0,(0,.47,0),(.145,.15,.14),(.76,.54,.36)),(1,(0,.66,0),(.23,.055,.18),(.34,.23,.14)),
                (2,(-.11,-.49,0),(.065,.22,.10),(.18,.22,.25)),(3,(.11,-.49,0),(.065,.22,.10),(.18,.22,.25))]:
                box(base+500+(n-301)*4+part,person+' clothing',offset,size,colour,parent=base+n)
    # Raised planting beds and cottages flank the traversable lanes.
    edge=-1 if i<3 else 1
    for k in range(3):
        box(base+600+k,'Planted furrow',(x-9+k*.55,.13,z-3+edge*1.25),(.18,.13,.75),(.39,.53,.14))
    for k in range(2):
        h=x-7+k*14
        back=z-5.5
        box(base+620+k*4,'Mill cottage',(h,1.10,back),(1.85,1.1,1.25),(.84,.68,.45))
        box(base+621+k*4,'Slate roof',(h,2.32,back),(2.08,.19,1.48),(.27,.31,.35))
        box(base+622+k*4,'Door',(h,.72,back+1.26),(.43,.72,.04),(.35,.23,.15))
        box(base+623+k*4,'Window',(h+1,.98,back+1.26),(.34,.35,.04),(.31,.52,.61))
    box(base+635,'Market counter',(x,.44,z-1.05),(1.45,.44,.22),(.55,.36,.20))
    box(base+636,'Market awning',(x,1.88,z-1.05),(1.60,.10,.62),(.70,.48,.20))
    for k in (0,1):
        box(base+637+k,'Awning post',(x-1.36+2.72*k,1.08,z-1.05),(.065,.76,.065),(.42,.29,.17))
    box(base+640,'Market footpath',(x,.008,z),(10,.007,.53),(.66,.58,.41))
scene.write_text('\n\n'.join(text)+'\n')
