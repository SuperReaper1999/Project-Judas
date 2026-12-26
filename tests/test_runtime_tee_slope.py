"""Drive a graded planar T through the crossbar or from its stem into either arm."""
import argparse
from functools import partial
import json
from pathlib import Path
import re

from test_runtime_grade import main
from test_runtime_road import prepare as road_fixture
from test_runtime_tee import check_image
from test_runtime_tee_grade import install_tiles


def prepare(out, unused, build, drive):
    project = road_fixture(out)
    install_tiles(project, build, [(50, -10, 46), (51, -10, -82)])
    direction = {'through': 0, 'left': -1, 'right': 1}[drive]
    if direction:
        scene = project.parent / 'Scenes/workshop.judas'
        scene.write_text(scene.read_text().replace('position -14 1 12', 'position -14.65 1 -18'))
    driver = project.parent / 'Assets/Scripts/workshop.js'
    text = driver.read_text()
    methods = '''    direction(){return DRIVE_DIRECTION;}
    project(x,z){return this.direction()?[ -24-z,x-25 ]:[x,z];}
    height(x,z,grade){return grade*(x+14-z+(this.direction()?-18:12));}
    tee(z,grade){
        return [[-14,z],[-14,z-9],[-14,32],[this.direction()?57:24,-10],[-14,-70]].map(p=>{
            const [x,wz]=this.project(p[0],p[1]);
            return {x,y:this.height(x,wz,grade),z:wz};
        });
    }
    grade(){return {junction:'T',landscape:'51',neighbour:'50',shoulder:3,clearance:.15};}
    probe(x,z,grade){
        const from={x,y:6,z},down={x:0,y:-1,z:0};
        // The turn starts with the car parked over the terrain seam.
        const car=world.entity('100');
        const deck=physics.raycast(from,down,12,{ignored:[car]});
        const bed=physics.raycast(from,down,12,{ignored:[car,world.entity('2')]});
        const expected=this.height(x,z,grade);
        if(deck?.entityId!=='2' || (bed?.entityId!=='50' && bed?.entityId!=='51') ||
           Math.abs(deck.point.y-expected)>.001 || Math.abs(deck.point.y-bed.point.y-.15)>.001 ||
           Math.abs(deck.normal.x/deck.normal.y+grade)>.001 || Math.abs(deck.normal.z/deck.normal.y-grade)>.001)
            throw Error("sloped deck or terrain clearance at "+x+","+z);
    }
    start(){
        const road=world.entity('2').terrain;
        if(!road.setRoad(this.tee(-7,.015),7,this.grade()))throw Error("initial sloped T");
        console.log("CREATED "+road.state.revision);
        this.setup();
    }
'''.replace('DRIVE_DIRECTION', str(direction))
    text = text[:text.index('    start(){')] + methods + text[text.index('    setup(){'):]
    first = text.index('        if(this.state.t===20)')
    last = text.index('        const selected=', first)
    text = text[:first] + '''        const t=this.state.t,slope=.025;
        if(t===20){
            const road=world.entity('2').terrain;
            const revisions=()=>['2','50','51'].map(id=>world.entity(id).terrain.state.revision);
            const before=revisions();
            if(!road.setRoad(this.tee(-10,slope),7,this.grade()))throw Error("sloped T grade");
            const after=revisions();
            const uneven=this.tee(-10,slope),banked=this.tee(-10,slope);
            uneven[4].y+=.1;
            banked[3].bank=1;
            for(const [points,expected] of [[uneven,'one plane'],[this.tee(-10,.075),'8 percent'],[banked,'zero bank']]){
                let reason='';
                try{road.setRoad(points,7,this.grade());}catch(e){reason=e.message;}
                if(!reason.includes(expected) || JSON.stringify(revisions())!==JSON.stringify(after))
                    throw Error("invalid sloped replacement: "+reason);
                console.log("SLOPE REJECT "+reason);
            }
            console.log("SLOPE EDIT "+JSON.stringify(after.map((value,i)=>value-before[i])));
        }
        if(t===20 || t===150){
            let mouths=0,tileSeam=0;
            for(const across of [-3,0,3])for(const offset of [-.05,0,.05]){
                for(const [x,z] of [[-14+across,-1+offset],[-14+across,-19+offset],[-5+offset,-10+across]]){
                    this.probe(...this.project(x,z),slope);
                    mouths++;
                }
                this.probe(-14+across,-18+offset,slope);
                tileSeam++;
            }
            console.log("SLOPE CLEAR "+JSON.stringify([t,mouths,tileSeam]));
        }
        const car=world.entity('100'),pos=car.transform.position;
        const direction=this.direction();
        const q=car.transform.rotation;
        const forwardX=-2*(q.x*q.z+q.w*q.y);
        const forwardZ=2*(q.x*q.x+q.y*q.y)-1;
        const heading=Math.atan2(direction*forwardX,-forwardZ);
        const exitDistance=direction*(pos.x+14);
        const exitHeading=Math.PI/2-.22*(pos.z+39);
        let steer=0,brake=false;
        // Use the level-T turn's entry, steering and exit correction on this deck.
        if(direction){
            if(pos.z < -34 || exitDistance > 1){
                const correction=Math.max(-1,Math.min(1,2*(exitHeading-heading)));
                steer=-direction*(heading<1.3 && exitDistance<6?1:correction);
            }
            brake=pos.z < -29 && exitDistance<7 && vehicleForwardSpeed(car)>5.5;
        }
        const deckGrade=t<20?.015:slope;
        const support=wheelsOf(car).filter(w=>{
            const s=w.wheel.state;
            return s.contact && s.contactEntityId==='2' &&
                   Math.abs(s.point.y-this.height(s.point.x,s.point.z,deckGrade))<.004;
        }).length;
        if(t>=135 && t<=450 && support===4)this.state.supported=(this.state.supported??0)+1;
        if(t===450)console.log("SLOPE CONTACT "+this.state.supported);
        if(t%15===0)console.log("ROAD "+JSON.stringify([t,pos.x,pos.y,pos.z,support,steer,
                                                       forwardX,forwardZ,car.velocity.x,car.velocity.z]));
''' + text[last:]
    text = text.replace('(pos.z < -5 && pos.z > -37 ? -.09 : 0)', 'steer')
    text = text.replace("input.held('vehicle_brake')", 'brake')
    driver.write_text(text)
    return project


def verify(log, cold, unused, drive):
    def read(label):
        return [json.loads(row) for row in re.findall(r'^JS: ' + label + r' (\[.*\])$', log, re.M)]

    tick = 0
    if cold:
        tick = int(re.search(r'LOADED (\d+)', log)[1])
        assert 90 <= tick <= 130 and not read('SLOPE EDIT')
    else:
        assert read('SLOPE EDIT') == [[1, 1, 1]], log[-600:]
        assert log.count('JS: SLOPE REJECT ') == 3, log[-600:]
    assert read('SLOPE CLEAR') == ([[150, 27, 9]] if cold else [[20, 27, 9], [150, 27, 9]])
    assert re.findall(r'SLOPE CONTACT (\d+)', log) == ['316'], log[-1600:]
    rows = [row for row in read('ROAD') if tick < row[0] <= 450]
    assert [row[0] for row in rows] == list(range((tick//15+1)*15,451,15)), rows
    assert all(row[4] == 4 for row in rows), rows
    if drive == 'through':
        assert rows[0][3] > -1 and rows[-1][3] < -32 and all(abs(row[1]+14) < 1 for row in rows), rows
    else:
        direction = -1 if drive == 'left' else 1
        approach = [row for row in rows if abs(row[1]+14)<1 and -30<row[3]<-23
                    and row[5]==0 and row[7]<-.95 and row[9]<-2]
        assert approach, rows
        assert any(row[0]>approach[-1][0] and direction*row[5]<-.5 and
                   direction*row[6]>.25 and row[7]<-.25 for row in rows), rows
        departure = [row for row in rows if direction*(row[1]+14)>10 and abs(row[3]+39)<2
                     and direction*row[6]>.95 and direction*row[8]>2]
        assert len(departure)>=2 and rows[-len(departure):]==departure, rows
        assert direction*(departure[-1][1]+14)>13 and direction*(departure[-1][1]-departure[0][1])>2, departure
    return rows


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--drive', choices=('through','left','right'), required=True)
    args = parser.parse_args()
    build = args.build.resolve()
    main(build, args.out.resolve(), prepare=partial(prepare, build=build, drive=args.drive),
         verify=partial(verify, drive=args.drive), check_image=check_image)
