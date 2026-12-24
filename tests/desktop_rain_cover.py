"""A static canopy, sliding cover and exposed/partially sheltered instances."""
import json
from pathlib import Path
import re
import sys

import desktop_rain_wetness


def configure(scene):
    text=scene.read_text().replace('next-id 21','next-id 23')
    for key in range(14,20):
        obj=re.search(rf'^object {key} .*?^end\n',text,re.M|re.S)[0]
        settings={'automaticCover':True}
        if key==16: settings['exposure']=.5
        if key in (15,17): settings['drainSeconds']=1
        changed=re.sub(r'^  script.0.properties .*',lambda _: '  script.0.properties '+json.dumps(json.dumps(settings)),obj,flags=re.M)
        text=text.replace(obj,changed.replace(' 2.48 0\n',' 2.48 -1.5\n'))
    for key,kind,x,z in [(21,'static',-2.1,-1.5),(22,'kinematic',0,-5)]:
        text+=f'''
object {key} "{kind} canopy"
 position {x} 3.54 {z}
 rotation 1 0 0 0
 scale 1 1 1
 render box
 render.half-extents .96 .1 .68
 render.radius .5
 render.color .38 .3 .17
 render.alpha 1
 render.secondary-color .8 .8 .8
 render.secondary-alpha 1
 render.mesh-asset ""
 render.texture-asset ""
 body {kind} box
 body.half-extents .96 .1 .68
 body.radius .5
 body.mass 1
 body.friction .8
 body.restitution 0
 body.initial-velocity 0 0 0
 body.managed false
 body.compound-count 0
end
'''
    scene.write_text(text)
    player=scene.parent.parent/'Assets/player.js'
    player.write_text(player.read_text().replace('    if(n===231)', '''    if(n===131||n===191){
      entity(22).moveKinematic({position:{x:0,y:3.54,z:n===131?-1.5:-5},rotation:{x:0,y:0,z:0,w:1}},.1);
    }
    if(n===231)''').replace('      console.log("RAIN_PROBE', '''      row.push(entity(22).transform.position.z);
      console.log("RAIN_PROBE'''))


def check(log,end):
    rows={r[0]:r for r in (json.loads(line.split('RAIN_PROBE ')[1])
                          for line in log.splitlines() if 'RAIN_PROBE [' in line)}
    def amount(t,i):
        return (1-rows[t][2+i][2]/(.88,.76,.56)[i%3])/(.2,.6,.8)[i%3]
    for n,row in rows.items():
        assert row[1]==(1 if n<231 else 0), row
        assert not row[2][3] and abs(amount(n,0))<1e-5, row
        for i in range(3):
            assert row[2+i][0]==row[5+i][0], row
    if 120 in rows:
        assert rows[120][-1]==-5 and amount(120,1)>.95
        assert abs(amount(120,2)-.5)<1e-5
    assert abs(rows[180][-1]+1.5)<.01 and .4<amount(180,1)<.7, rows[180]
    assert abs(rows[220][-1]+5)<.01 and amount(220,1)>amount(190,1)+.1, rows[220]
    assert abs(amount(220,2)-.5)<1e-5
    assert all(abs(amount(220,i)-1)<1e-5 for i in (3,4,5))
    assert abs(amount(270,3)-.5125)<.01 and abs(amount(270,4)-.8375)<.01
    assert abs(amount(350,3)-.17)<.02 and abs(amount(350,4)-.5042)<.01
    assert not rows[end][5][3]
    if end==500:
        assert all(not v[3] for v in rows[end][2:8]), rows[end]
    return rows


if __name__=='__main__':
    desktop_rain_wetness.run(*(Path(arg).resolve() for arg in sys.argv[1:]),cover=sys.modules[__name__])
