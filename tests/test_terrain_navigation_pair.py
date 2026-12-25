"""Motor-driven link traversal between two live terrain owners, before and after a dab."""
import json
from pathlib import Path
import re
import sys

from test_river_pair import ROOT, fixture
from test_terrain_pair import main


def prepare(out):
    project,scene=fixture(out,0)
    text=scene.read_text().replace('position 2 -0.9 10','position 0 1.3 4')
    original=(ROOT/'projects/terrain_v2_workshop/Scenes/highlands.judas').read_text()
    surface=''.join(re.findall(r'^ nav\.surface\..*\n',original,re.M)).replace('25 12 25','32 12 32')
    extra=(ROOT/'projects/native_delivery/Tests/services/navigation.scene').read_text()
    agent=''.join(re.findall(r'^ nav\.agent\..*\n',extra,re.M)).replace('avoidance "1"','avoidance "0"').replace('speed "3"','speed "4"')
    link=re.search(r'^object 67 .*?^end\n',extra,re.M|re.S)[0].replace('position -5 1 13','position 0 0 0')
    text=text.replace('  terrain.asset ',surface+'  terrain.asset ').replace(' motor.enabled true',agent+' motor.enabled true')
    assert text.count('nav.surface.enabled')==2 and text.count('nav.agent.enabled')==1
    scene.write_text(text+link)
    player=project.parent/'Assets/scripts/player.js'
    script=player.read_text().replace('import {physics,','import {navigation,physics,')
    script=script.replace('STILLWATER / BASIC WATER','LIVE NAVIGATION / TWO TILES').replace(
        'WASD + mouse: explore | Space: jump / swim up | Q: dive','Automatic walk across the link').replace(
        'Drift across the tile boundary.', 'Return after a shared raise.')
    script=script.replace('restore(){this.start();}',"restore(){this.start();console.log('RESUME '+this.state.t);}")
    script=script[:script.index(' presentationUpdate(){')]+""" presentationUpdate(){this.camera(this.entity.presentedTransform);}
 fixedUpdate(dt){
  const m=this.entity.character, s=m.state, pos=this.entity.transform.position;
  const a=this.entity.navigation, link=world.entity('67');
  const left=world.entity('50').terrain,right=world.entity('51').terrain;
  const t=this.state.t=(this.state.t??0)+1;
  const point=z=>({x:0,y:.3,z});
  const sample=z=>navigation.sample(point(z),2);
  const bed=z=>physics.raycast({x:0,y:4,z},{x:0,y:-1,z:0},8,{ignored:[this.entity]}).point.y;
  if(t===10){
   console.log('NAV '+JSON.stringify([left.state.navigation,right.state.navigation,sample(4)?.surface.id,sample(-4)?.surface.id,navigation.errors]));
   if(!link.setNavigationLink({enabled:false,localStart:point(1.5),localEnd:point(-1.5),radius:.6,bidirectional:true}))throw Error("link setup");
   a.setDestination(point(-4));
  }
  if(t===25||t===205){
   if(t===25){
    console.log('BLOCK '+JSON.stringify([link.navigationLink.enabled,a.state.path.status,a.state.onLink,pos.z]));
    a.clear();
    if(!link.setNavigationLink({enabled:true}))throw Error("enable");
   }
   if(t===205)this.state.yaw=Math.PI;
   if(!a.setDestination(point(t===25?-4:4)))throw Error("destination");
  }
  if(t===20||t===200){
   console.log('BED '+JSON.stringify([t,bed(1.5),bed(-1.5),sample(1.5).position.y,sample(-1.5).position.y]));
  }
  if(t===165){
   if(!left.surfaceBrush(point(0),{kind:'raise',strength:.35,radius:4,neighbour:'51'}))throw Error("paired raise");
   console.log("EDIT once");
  }
  const n=a.state;
  let v={x:0,y:0,z:0};
  if(t>=25 && n.onLink){
   if(n.link.id!=='67')throw Error("wrong link");
   const delta=n.linkEnd.z-pos.z;
   if(Math.abs(delta)<.08 && s.supported && s.supportEntityId===(t<165?"51":"50")){
    console.log("EXIT "+JSON.stringify([t,pos.z,s.supportEntityId,a.completeLink(),a.completeLink()]));
   }else v.z=Math.sign(delta)*Math.min(4,Math.abs(delta)/dt);
  }else if(t>=25 && n.reached){
   console.log('DONE '+JSON.stringify([t,pos.z,s.supportEntityId,n.path.status]));
   a.clear();
  }else if(n.path.status==='complete')v=n.steering;
  m.velocity={x:v.x,y:m.velocity.y,z:v.z};
  if(t<=375)console.log("STEP "+JSON.stringify([t,pos.x,pos.y,pos.z,s.supported,s.supportEntityId,n.path.status,n.onLink]));
 }
 uiUpdate(){if(this.hud)this.hud.get('counter').text='Tile '+this.entity.character.state.supportEntityId+' / tick '+this.state.t;}
 destroy(){input.pointerCapture=false;world.clearView();}
}
"""
    player.write_text(script)
    return project


def verify(log,cold=False):
    def records(label):
        return [json.loads(row) for row in re.findall(r'JS: '+label+r' (\[.*\])',log)]
    if cold:
        tick=int(re.search(r'JS: RESUME (\d+)',log)[1])
        assert 165<tick<200 and 'EDIT once' not in log and not records('NAV')
    else:
        assert records('NAV')==[[True,True,'50','51',[]]]
        (enabled,status,linked,z),=records('BLOCK')
        assert not enabled and status=='failed' and not linked and abs(z-4)<.02
        assert log.count('EDIT once')==1
    beds=records('BED')
    assert [b[0] for b in beds]==([200] if cold else [20,200])
    _,h1,h2,n1,n2=beds[-1]
    assert .53<h1<.54 and abs(h1-h2)<.001 and all(.55<n<.8 for n in (n1,n2)),beds
    if not cold:
        assert all(.29<h<.31 for h in beds[0][1:3])
        assert all(new-old>.15 for new,old in zip((n1,n2),beds[0][3:]))
    legs=[(205,1,'51','50')]
    if not cold:legs.insert(0,(25,-1,'50','51'))
    steps=records('STEP')
    if not cold:
        blocked=[r for r in steps if 12<=r[0]<25]
        assert len(blocked)==13 and all(r[4] and r[5]=='50' and r[6]=='failed' and not r[7]
                                        and abs(r[3]-4)<.02 for r in blocked)
    first=tick+1 if cold else 160
    idle=[r for r in steps if first<=r[0]<205]
    assert [r[0] for r in idle]==list(range(first,205))
    assert all(r[4] and r[5]=='51' and abs(r[3]+4)<.31 for r in idle),idle
    exits=records('EXIT')
    arrivals=records('DONE')
    assert len(legs)==len(exits)==len(arrivals),(exits,arrivals)
    for (start,direction,source,target),exit_row,arrival in zip(legs,exits,arrivals):
        end,z,owner,status=arrival
        assert owner==target and status=='complete' and abs(z-4*direction)<.31
        assert start<exit_row[0]<end and abs(exit_row[1]-1.5*direction)<.081
        assert exit_row[2:]==[target,True,False],exit_row
        walk=[row for row in steps if start<=row[0]<=end]
        assert [r[0] for r in walk]==list(range(start,end+1))
        assert all(abs(r[1])<.1 and r[4] and r[5] in (source,target) for r in walk)
        assert walk[0][5]==source and walk[-1][5]==target
        changes=[b for a,b in zip(walk,walk[1:]) if a[5]!=b[5]]
        assert len(changes)==1 and abs(changes[0][3])<.12 and changes[0][7],changes
        assert all(-.01<(b[3]-a[3])*direction<.08 and abs(b[2]-a[2])<.08
                   for a,b in zip(walk,walk[1:]))
        assert all(r[6]=='complete' and r[7] for r in walk if abs(r[3])<1)
        expected=1.217 if direction<0 else 1.567
        assert abs(changes[0][2]-expected)<.025,changes
    # Publication timing varies while the brush edge lifts the resting
    # motor. Bound the observed drift independently of the agent's radius.
    assert abs(exits[-1][1]-1.455)<.005 and abs(arrivals[-1][1]-3.729)<.005
    return beds[-1],exits[-1][:1]+exits[-1][2:],arrivals[-1][:1]+arrivals[-1][2:]


if __name__=='__main__':
    main(Path(sys.argv[1]).resolve(),Path(sys.argv[2]).resolve(),
         prepare=prepare,verify=verify,save_frame=96,cold_all=True)
