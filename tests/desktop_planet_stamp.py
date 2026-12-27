"""Guarded desktop test: desktop_planet_stamp.py BUILD NEW_DIRECTORY."""
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def vector(*v):
    return ' '.join(map(str, v))


def patch(build, root, template, index, x, z):
    # Four independently projected +Y charts around the north pole.
    name = f'quarter{index}'
    src = root/'Authoring'/(name+'.judasterrain2')
    dest = root/'Assets/terrain'
    author = build/'judas_terrain_author'
    subprocess.run([author,'v2-planet',src.parent/'planet.json',src,str(x), '1',str(z),'32'],check=True)
    subprocess.run([author,'v2-native',src,dest/(name+'.judasmodel')],check=True)
    obj = template.replace('object 1 ', f'object {10+index} ')
    for ext in ('judasmodel','judasterrain','preview.tga'):
        meta = (dest/('highlands.'+ext+'.judasmeta')).read_text()
        key = re.search(r'id "([^"]+)"',meta)[1]
        new = str(1+index)+key[1:]
        (dest/(name+'.'+ext+'.judasmeta')).write_text(meta.replace(key,new).replace('highlands.',name+'.'))
        obj = obj.replace(key,new)
    # Model +Y is the centre ray. Project +X onto its tangent plane.
    length = math.sqrt(x*x+1+z*z)
    a,b,c = x/length,1/length,z/length
    k = math.hypot(b,c)
    w = math.sqrt(1+k+b+b/k)/2
    quat = vector(w,(c+c/k)/(4*w),a*c/k/(4*w),(-a*b/k-a)/(4*w))
    obj = re.sub(r' rotation .*',' rotation '+quat,obj)
    obj = obj.replace('position 0 0 0','position '+vector(a*1000,b*1000-1000,c*1000))
    return re.sub(r'^ nav\..*\n','',obj,flags=re.M)


def fixture(build, out, charts):
    root = out/'game'
    shutil.copytree(ROOT/'projects/terrain_v2_planet_workshop',root)
    if os.getenv('JUDAS_CHECK_TEXTURE'):
        # A periodic two-axis witness with a constant green channel. White
        # fallback, chart-aligned restarts and missing layers are visible.
        from PIL import Image
        texture=root/'Assets/terrain/stripe.tga'
        im=Image.new('RGB',(128,128))
        im.putdata([(int(133+114*math.cos(x*math.pi/64)),255,int(130+116*math.sin(y*math.pi/64)))
                    for y in range(128) for x in range(128)])
        im.save(texture)
        shutil.copy(ROOT/'projects/terrain_v2_workshop/Assets/terrain/sand.tga.judasmeta',
                    str(texture)+'.judasmeta')
    scene = root/'Scenes/highlands.judas'
    text = scene.read_text()
    original = re.search(r'^object 1 .*?^end\n',text,re.M|re.S)[0]
    replacement = ''
    if charts:
        for i,(x,z) in enumerate((x,z) for x in (-1,1) for z in (-1,1)):
            replacement += patch(build,root,original,i,x/128,z/128)
    else:
        # Rotate the +X/+Y/+Z cube corner to world up.
        t = 1/math.sqrt(3)
        w = math.sqrt((1+t)/2)
        rotation = [w,-t/(2*w),0,t/(2*w)]
        text = text.replace('1000,', '1000,\\"rotation\\":'+json.dumps(rotation)+',',1)
    text = text.replace(original,replacement)
    text = re.sub(' world-origin .*',' world-origin 0 1000 0',text)
    text = re.sub(' position -92.*',' position 0 -1000 0',text)
    text = re.sub(' position 0.055.*',' position 0 4 0',text)
    text = re.sub(r"^ ui[.].*\n","",text,flags=re.M)
    scene.write_text(text)
    (root/'Assets/scripts/explorer.js').write_text("""import {world,physics,console} from 'judas';
export default class Probe {
 constructor({entity}){this.entity=entity;}
 update(){
  const p=world.entity('3');
  this.ready=p.preparePlanetCollision(world.toAbsolute(this.entity.transform.position));
 }
 fixedUpdate(){
  if(!this.ready || this.done)return;
  const hits=[];
  for(const x of [-1,0,1])for(const z of [-1,0,1]){
   const h=physics.raycast({x,y:8,z},{x:0,y:-1,z:0},16,{ignored:[this.entity]});
   hits.push(h?h.point.y:-100);
  }
  console.log("PLANET "+JSON.stringify(hits));
  this.done=true;
 }
 presentationUpdate(){
  world.setView({position:{x:0,y:14,z:20},rotation:{w:.9659258,x:-.258819,y:0,z:0}},60);
 }
}
""")
    return root/'terrain_v2_planet_workshop.judasproj',scene


def check_colour(out, charts):
    from PIL import Image
    after = Image.open(out/'edit.layer.png').convert('RGB')
    w,h = after.size
    y = int(h*.55)
    # The centre and both outer edges must show the second (brown) layer.
    # A flat, unpainted or missing globe cannot pass by matching itself.
    r,g,b = after.getpixel((int(w*.48),y))
    assert r>g+10 and g>b+20, (r,g,b)
    if charts:
        before = Image.open(out/'edit.applied.png').convert('RGB')
        bright = [x for x in range(w//4, 3*w//4) if before.getpixel((x,y))[1]>140]
        assert len(bright)>w//5
        for edge in (bright[0], bright[-1]):
            left,right = (after.getpixel((edge+i,y)) for i in (-6,6))
            assert max(abs(a-b) for a,b in zip(left,right))<20, (edge,left,right)
            assert all(r>g and g>b for r,g,b in (left,right)), (edge,left,right)


def check_texture(out):
    from PIL import Image
    for file in ('edit.layer.png','play.0.png'):
        image=Image.open(out/file).convert('RGB')
        w,h=image.size
        # A fallback tint has no repeated peaks. A restart at a chart rim
        # creates a step instead of the smooth periodic witness.
        row=[image.getpixel((x,int(h*.55)))[0] for x in range(int(w*.26),int(w*.69))]
        pairs=list(zip(row,row[1:]))
        assert min(row)<55 and max(row)>85 and sum(a<62<=b for a,b in pairs)>=4,(out,file)
        assert max(abs(a-b) for a,b in pairs)<16,(out,file)


def check(build,out,charts,api,size):
    out.mkdir(parents=True)
    project,scene=fixture(build,out,charts)
    env=dict(os.environ,SDL_AUDIODRIVER='dummy',JUDAS_GRAPHICS=api)
    for key in ('CONFIG','STATE','CACHE','DATA'):
        env['XDG_'+key+'_HOME']=str(out/key)
    if size=='1920x1080':
        env['JUDAS_EDITOR_AUTOTEST_1080']='1'
    def launch(name,**args):
        log=out/(name+'.log')
        with log.open('w') as f:
            subprocess.run([build/'judas_editor',project],cwd=ROOT,timeout=150,check=True,
                           env=dict(env,JUDAS_EDITOR_AUTOTEST=str(out/name),**args),
                           stdout=f,stderr=subprocess.STDOUT)
        data=log.read_text()
        assert ('renderer=Vulkan' in data)==(api=='vulkan') and 'FAIL' not in data,log
        return data
    smoothing = bool(os.getenv("JUDAS_CHECK_SMOOTH"))
    textured = bool(os.getenv('JUDAS_CHECK_TEXTURE'))
    globe = textured or os.environ.get('JUDAS_CHECK_GLOBE')=='1'
    stroke = globe or os.environ.get('JUDAS_CHECK_STROKE')=='1'
    edit=launch('edit',JUDAS_EDITOR_AUTOTEST_COMMANDS='planet-smooth' if smoothing else 'planet-texture' if textured else 'planet-paint' if globe else 'planet-stroke' if stroke else 'planet-stamp')
    if stroke or smoothing:
        assert 'saved planet stroke: PASS' in edit
    assert '[drawable] '+size in edit and 'saved geographic stamp: PASS' in edit
    if globe:
        if not textured: check_colour(out,charts)
        descriptor=json.loads(json.loads(re.search(r'planet.surface (".*")',scene.read_text())[1]))
        if textured:
            assert descriptor['paint']['textures']==['','8a220000000000000000000000000007','','']
        # One swept stroke is materialised as canonical RGBA samples.
        # Check its actual coverage and layer, including the exposed edges.
        assert descriptor['version']==3 and descriptor['paint']['strokes']==[]
        import struct
        _, marker, digest, raw=descriptor['earthworks'].split()
        assert marker=='G' and len(digest)==64
        ink=[]
        while raw:
            end=19+int(raw[15:19],16)
            block,raw=raw[19:end],raw[end:]
            while block:
                bits=int(block[3],16)
                block=block[4+8*(bits&1):]
                if bits&2:
                    ink.append(struct.unpack('!ffff',bytes.fromhex(block[:32])))
                    block=block[32:]
        assert len(ink)>128 and all(not (r or b or a) and g>0 for r,g,b,a in ink)
        assert max(g for _,g,_,_ in ink)>.95
    if charts:
        ids=re.findall('terrain.asset "([^"]+)"',scene.read_text())
        assert len(set(ids))==len(ids)==4
        grids=[json.loads((project.parent/'Authoring'/('planet-'+key+'.judasterrain2')).read_text()) for key in ids]
        if textured: assert all(g["layerTextures"]==descriptor["paint"]["textures"] for g in grids)
        a,b,c,d=[g['heights'] for g in grids]
        assert a[-33:]==b[:33] and c[-33:]==d[:33]
        assert a[32::33]==c[::33] and b[32::33]==d[::33]
        assert (1<a[-1]<1.95) if smoothing else (1.95<a[-1]<=2)
        if stroke:
            assert max(max(g["heights"]) for g in grids)<=2
            w,x,y,z=[g['weights'] for g in grids]
            assert w[-33:]==x[:33] and y[-33:]==z[:33]
            assert w[32::33]==y[::33] and x[32::33]==z[::33]
            if globe:
                assert w[-33][1]>.35 and z[32][1]>.35
            assert w[-1][1]>.95 and w[0][1]==0
            assert all(any(t[1]>.85 for t in g['weights']) for g in grids)
    for suffix in ['0.play','0.drive','0.resident','0.capture','1.quit']:
        (out/('play.'+suffix)).touch()
    play=launch('play',JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1',JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1')
    assert 'finished 0' in play and 'diagnostics=0' in play, out
    if textured: check_texture(out)
    hits=json.loads(re.search(r'PLANET (\[.*?\])',play)[1])
    assert len(hits)==9 and ((min(hits)>1 and max(hits)<1.95) if smoothing else (min(hits)>1.85 and max(hits)<=2.01)),hits
    print(api,size,charts,hits,flush=True)


if __name__=='__main__':
    build,out=(Path(x).resolve() for x in sys.argv[1:])
    for api in ('opengl','vulkan'):
        for size in ('1280x720','1920x1080'):
            for charts in (True,False):
                check(build,out/(api+size+str(charts)),charts,api,size)
