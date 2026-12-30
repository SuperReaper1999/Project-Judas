"""Generate a disposable stock Animation Studio recovery project."""
from pathlib import Path
import json, base64, sys, shutil, math
import numpy as np
from pose import keys, angle, supine
fall = len(sys.argv)>2 and sys.argv[2]=="fall"
face_up = len(sys.argv) > 2 and sys.argv[2] == "supine"
if face_up:
 from pose import supine as keys
here=Path(__file__).parent
stock=here.parents[1]/'projects/animation_studio'
out=Path(sys.argv[1]).resolve()
for sub in ['Assets/scripts','Assets/models','Imports','Sources','Scenes']:
 (out/sub).mkdir(parents=True,exist_ok=True)
def read(p):return json.loads(p.read_text())
def save(p,x):p.write_text(json.dumps(x,indent=2))
g=read(stock/'Sources/performer.gltf')
data=bytearray(base64.b64decode(g['buffers'][0]['uri'].split(',')[1]))
def array(x,kind):
 while len(data)%4:data.append(0)
 b=np.array(x,dtype='<f4').tobytes()
 g['bufferViews'].append(dict(buffer=0,byteOffset=len(data),byteLength=len(b)))
 data.extend(b)
 a=dict(bufferView=len(g['bufferViews'])-1,componentType=5126,count=len(x),type=kind)
 if kind=='SCALAR':a.update(min=[min(x)],max=[max(x)])
 g['accessors'].append(a)
 return len(g['accessors'])-1
def unit(x):return x/np.linalg.norm(x)
def inv(q):return q*[1,-1,-1,-1]
def mul(a,b):return np.r_[a[0]*b[0]-a[1:]@b[1:],a[0]*b[1:]+b[0]*a[1:]+np.cross(a[1:],b[1:])]
def align(a,b):
 a,b=unit(np.array(a)),unit(np.array(b))
 return unit(np.r_[1+a@b,np.cross(a,b)])
def pitch(t):
 t=-math.radians(t)/2
 return np.array([math.cos(t),math.sin(t),0,0])
def vec(v):return ' '.join('%.9g'%x for x in v)
names=['Pivot','Cranial']+[k+s for s in 'AB' for k in ('Shoulder','Elbow','Palm','Thigh','Shin','Sole')]
parents=[-1,0,0,2,3,0,5,6,0,8,9,0,11,12]
offsets=[.222,.01,-.206,-.1815,0,-.217,-.222,-.04]
half=[(.194,.308,.127),(.10,.114,.10),(.055,.195,.055),(.044,.17,.044),(.051,.032,.064),(.077,.209,.078),(.064,.208,.062),(.068,.041,.154)]
mass=[32,5,2.1,1.4,.55,8,4,1.35]
clip=dict(name='Rise',channels=[],samplers=[])
time=array([r[0]/60 for r in keys],'SCALAR')
globalQ=[]
back=dict(name='BackRise',channels=[],samplers=[])
backTime=array([r[0]/60 for r in supine],'SCALAR') if fall else None
backQ=[]
fixture=(here.parents[1]/'tests/fixtures/animation/ragdoll.judas').read_text()
scene=fixture.split('object 10 ')[0].replace('0.8 0.8 0.8','0.18 0.23 0.30').replace('0.8 0.8 0.8','0.2 0.2 0.2').replace('body.friction 0.6','body.friction 0.95').replace('body.restitution 0.1','body.restitution 0')
scene=scene.replace('  next-id','  linear-rendering true\n  next-id')
if len(sys.argv)>2 and sys.argv[2]=='blocked':
 floor=scene[scene.index('object 1 "Floor"'):scene.index('object 3 "Uniform gravity"')]
 scene+=floor.replace('1 "Floor"','2 "Ceiling"').replace('0 -0.3 0','0 1.22 0').replace('25 0.3 25','1.05 0.06 1.6').replace('0.18 0.23 0.30','0.8 0.34 0.12')
scene+='''object 10 "Performer"
  position 0 -0.845 0
  rotation 1 0 0 0
  scale 1 1 1
  render mesh
  render.half-extents 1 1 1
  render.radius 1
  render.color 1 1 1
  render.alpha 1
  render.secondary-color 1 1 1
  render.secondary-alpha 1
  render.mesh-asset "e776062a1af7fd60be7830787eb3fdfd"
  render.texture-asset ""
  scripts 1
  script.0.id 1
  script.0.asset "40047076cbccb2d602c2db98300697f3"
  script.0.enabled true
  script.0.properties "{}"
  animation.enabled true
  animation.play-on-start true
  animation.loop false
  animation.clip "Rise"
  animation.speed 1
  animation.time 0
  ragdoll.enabled true
  ragdoll.play-on-start false
  ragdoll.self-collision true
  ragdoll.bones 14
'''
scene+='  ragdoll.physical-animation '+json.dumps(json.dumps(dict(enabled=True,solverDrives=True,regions=[])))+"\n"
studio=read(stock/'Scenes/studio.judas')
fields=next(o['fields'] for o in studio['data']['objects'] if 'motor.enabled' in o['fields'])
for field,val in fields.items():
 if field.startswith('motor.'):
  if field=='motor.enabled':val='true' if fall else 'false'
  scene+='  '+field+' '+(vec(val) if isinstance(val,list) else str(val))+'\n'
for i,name in enumerate(names):
 node=next(k for k,n in enumerate(g['nodes']) if n['name']==name)
 a=i if i<8 else i-6
 M=pitch(0)
 if a in [2,3,5,6]:M=align([0,-1,0],g['nodes'][node+1]['translation'])
 if a==4:M=align([0,0,-1],[-1 if i==4 else 1,0,0])
 q=[mul(pitch(r[a+1] if face_up else angle(r, a, i)),inv(M)) for r in keys]
 parent=parents[i]
 local=q if not i else [mul(inv(p),v) for p,v in zip(globalQ[parent],q)]
 globalQ.append(q)
 clip['channels'].append(dict(sampler=i,target=dict(node=node,path='rotation')))
 clip['samplers'].append(dict(input=time,output=array([np.roll(v,-1) for v in local],'VEC4'),interpolation='LINEAR'))
 if fall:
  rotations=[mul(pitch(r[a+1]),inv(M)) for r in supine]
  local=rotations if not i else [mul(inv(p),v) for p,v in zip(backQ[parent],rotations)]
  backQ.append(rotations)
  back['channels'].append(dict(sampler=i,target=dict(node=node,path='rotation')))
  back['samplers'].append(dict(input=backTime,output=array([np.roll(v,-1) for v in local],'VEC4'),interpolation='LINEAR'))
 off=[0,offsets[a],-.042 if a==4 else -.055 if a==7 else 0]
 offset=mul(mul(M,np.r_[0,off]),inv(M))[1:]
 props={'joint':json.dumps(name),'parent':json.dumps(names[parent] if i else ''),'shape':0,'offset':vec(offset),'orientation':vec(M),'half-extents':vec(half[a]),'radius':.05,'mass':mass[a],'friction':.95,'restitution':0,'layer':0,'mask':2**64-1,'suppress-parent':'true','auto-anchors':'true','constraint':2,'enabled':'true','anchor-a':'0 0 0','anchor-b':'0 0 0','frame-a':'1 0 0 0','frame-b':'1 0 0 0','limits':'false','lower':-2.9,'upper':2.9}
 # The passive benchmark has no recovery controller. Its bind-local X
 # hinge allows a nod but prevents free rotation after impact.
 if name == 'Cranial' and '--passive-neck' in sys.argv[2:]:
  props.update(constraint=1, limits='true', lower=-.65, upper=.65)
 for k,v in props.items():scene+=f'  ragdoll.bone.{i}.{k} {v}\n'
if fall:
 scene=scene.replace('0 -0.845 0','0 0 0').replace('animation.clip "Rise"','animation.clip "Idle"')
 g['animations'].append(back)
(out/'Scenes/studio.judas').write_text(scene+'end\n')
g['animations'].append(clip)
g['buffers'][0].update(uri='data:application/octet-stream;base64,'+base64.b64encode(data).decode(),byteLength=len(data))
save(out/'Sources/performer.gltf',g)
recipe=read(stock/'Imports/performer.judasimport')
recipe['clips'].append(dict(sourceClip='Rise',name='Rise',loop=False,events=[]))
if fall:recipe['clips'].append(dict(sourceClip='BackRise',name='BackRise',loop=False,events=[]))
save(out/'Imports/performer.judasimport',recipe)
project=read(stock/'animation_studio.judasproj')
project['data'].update(name='Recovery Lab',exportScenes=['Scenes/studio.judas'],runtimeAssets=[],saveIdentity='aa67b95f6c874156b8663e27b2fec60138fd540b3d7ed175b9c6dec8f78c9781')
save(out/'lab.judasproj',project)
for f in ['Assets/models/performer.judasmodel.judasmeta','Assets/scripts/lab.js.judasmeta','Sources/LICENSE.txt']:
 shutil.copyfile(stock/f,out/f)
shutil.copyfile(here/'lab.js',out/'Assets/scripts/lab.js')
