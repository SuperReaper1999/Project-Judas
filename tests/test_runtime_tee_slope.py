"""Drive a graded T or crossroads straight through or around a turn."""
import argparse
from functools import partial
import json
from pathlib import Path
import re

from test_runtime_grade import main
from test_runtime_road import prepare as road_fixture
from test_runtime_tee import check_image
from test_runtime_tee_grade import install_tiles


def prepare(out, unused, build, drive, crossroads=False, sloped=False):
    project = road_fixture(out)
    install_tiles(project, build, [(50, -10, 46), (51, -10, -82)])
    direction = {'through': 0, 'left': -1, 'right': 1}[drive]
    if direction:
        scene = project.parent / 'Scenes/workshop.judas'
        scene.write_text(scene.read_text().replace('position -14 1 12', 'position -14.65 1 -18'))
    driver = project.parent / 'Assets/Scripts/workshop.js'
    text = driver.read_text()
    methods = '''    direction(){return DRIVE_DIRECTION;}
    crossroads(){return ROAD_LAYOUT==='X';}
    project(x,z){return this.direction()?[ -24-z,x-25 ]:[x,z];}
    height(x,z,grade){return SLOPED_DECK?grade*(x+14-z+(this.direction()?-18:12)):grade;}
    controls(z,grade){
        const points=[[-14,z],[-14,z-9],[-14,32],[this.direction()?57:24,-10],[-14,-70]];
        if(this.crossroads())points.push([-52,-10]);
        return points.map(p=>{
            const [x,wz]=this.project(p[0],p[1]);
            return {x,y:this.height(x,wz,grade),z:wz};
        });
    }
    grade(){return {junction:ROAD_LAYOUT,landscape:'51',neighbour:'50',shoulder:3,clearance:.15};}
    revisions(){return ['2','50','51'].map(id=>world.entity(id).terrain.state?.revision??0);}
    probe(x,z,grade,owner){
        const from={x,y:6,z},down={x:0,y:-1,z:0};
        // The turn starts with the car parked over the terrain seam.
        const car=world.entity('100');
        const deck=physics.raycast(from,down,12,{ignored:[car]});
        const ignored=[car,world.entity('2')];
        if(owner)ignored.push(world.entity(owner==='50'?'51':'50'));
        const bed=physics.raycast(from,down,12,{ignored});
        const expected=this.height(x,z,grade);
        const slope=SLOPED_DECK?grade:0;
        if(deck?.entityId!=='2' || (bed?.entityId!=='50' && bed?.entityId!=='51') ||
           (owner && bed.entityId!==owner) ||
           Math.abs(deck.point.y-expected)>.001 || Math.abs(deck.point.y-bed.point.y-.15)>.001 ||
           Math.abs(deck.normal.x/deck.normal.y+slope)>.001 || Math.abs(deck.normal.z/deck.normal.y-slope)>.001)
            throw Error("deck or terrain clearance at "+x+","+z);
        if(this.crossroads() && Math.abs(z+18)<.06 && bed.surface!=='rock')
            throw Error("crossroads changed seam paint");
        return deck.point.y-bed.point.y;
    }
    start(){
        const road=world.entity('2').terrain;
        const points=this.controls(-7,.015);
        if(this.crossroads()){
            const before=this.revisions().slice(1);
            if(!road.setRoad(points,7,{junction:ROAD_LAYOUT}) ||
               JSON.stringify(before)!==JSON.stringify(this.revisions().slice(1)))
                throw Error("crossroads grade must be explicit");
            console.log("X OPT IN");
        }
        if(!road.setRoad(points,7,this.grade()))throw Error("initial junction grade");
        console.log("CREATED "+road.state.revision);
        this.setup();
    }
'''
    text = text[:text.index('    start(){')] + methods + text[text.index('    setup(){'):]
    first = text.index('        if(this.state.t===20)')
    last = text.index('        const selected=', first)
    text = text[:first] + '''        const t=this.state.t,crossroads=this.crossroads();
        const grade=SLOPED_DECK?.025:0;
        if(t===20){
            const road=world.entity('2').terrain;
            const points=this.controls(-10,grade);
            const before=this.revisions();
            if(!road.setRoad(points,7,this.grade()))throw Error("junction grade");
            const after=this.revisions();
            const uneven=points.map(p=>({...p})),banked=points.map(p=>({...p}));
            uneven[uneven.length-1].y+=.1;
            banked[3].bank=1;
            const rejected=[[banked,'zero bank'],[uneven,'one plane']];
            if(SLOPED_DECK)rejected.push([this.controls(-10,.075),'8 percent']);
            if(crossroads){
                const misplaced=points.slice(),outside=points.slice();
                misplaced[5]=points[3];
                const [x,z]=this.direction()?this.project(-14,-74):[-70,-10];
                outside[this.direction()?4:5]={x,y:this.height(x,z,grade),z};
                rejected.push([points.slice(0,-1),'and left'],
                              [misplaced,'Extend each approach'],[outside,'entire road and shoulder']);
            }
            for(const [bad,expected] of rejected){
                let reason='';
                try{road.setRoad(bad,7,this.grade());}catch(e){reason=e.message;}
                if(!reason.includes(expected) || JSON.stringify(this.revisions())!==JSON.stringify(after))
                    throw Error("invalid junction replacement: "+reason);
                console.log("WITNESS REJECT "+reason);
            }
            console.log("WITNESS EDIT "+JSON.stringify(after.map((value,i)=>value-before[i])));
        }
        if(t===20 || t===150){
            let mouths=0,tileSeam=0;
            const gaps=[];
            for(const across of [-3,0,3])for(const offset of [-.05,0,.05]){
                const probes=[[-14+across,-1+offset],[-14+across,-19+offset],[-5+offset,-10+across]];
                if(crossroads)probes.push([-23+offset,-10+across]);
                for(const [x,z] of probes){
                    gaps.push(this.probe(...this.project(x,z),grade));
                    mouths++;
                }
                // At the shared edge, verify both landscape bodies independently.
                if(crossroads && SLOPED_DECK && offset===0){
                    const north=this.probe(-14+across,-18,grade,'50');
                    const south=this.probe(-14+across,-18,grade,'51');
                    if(Math.abs(north-south)>.0001)throw Error("shared edge heights differ");
                    gaps.push(north,south);
                    tileSeam+=2;
                }else{
                    gaps.push(this.probe(-14+across,-18+offset,grade));
                    tileSeam++;
                }
            }
            console.log("WITNESS CLEAR "+JSON.stringify([t,mouths,tileSeam]));
            if(crossroads && SLOPED_DECK)
                console.log("WITNESS GAP "+JSON.stringify([t,Math.min(...gaps),Math.max(...gaps)]));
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
        const deckGrade=t<20?.015:grade;
        const support=wheelsOf(car).filter(w=>{
            const s=w.wheel.state;
            return s.contact && s.contactEntityId==='2' &&
                   Math.abs(s.point.y-this.height(s.point.x,s.point.z,deckGrade))<.004;
        }).length;
        if(t>=135 && t<=450 && support===4)this.state.supported=(this.state.supported??0)+1;
        if(t===450)console.log("WITNESS CONTACT "+this.state.supported);
        if(t%15===0)console.log("ROAD "+JSON.stringify([t,pos.x,pos.y,pos.z,support,steer,
                                                       forwardX,forwardZ,car.velocity.x,car.velocity.z]));
''' + text[last:]
    layout = 'X' if crossroads else 'T'
    text = text.replace('DRIVE_DIRECTION', str(direction)).replace('ROAD_LAYOUT', json.dumps(layout))
    text = text.replace('SLOPED_DECK', json.dumps(not crossroads or sloped))
    text = text.replace('WITNESS', 'X' if crossroads else 'SLOPE')
    text = text.replace('(pos.z < -5 && pos.z > -37 ? -.09 : 0)', 'steer')
    text = text.replace("input.held('vehicle_brake')", 'brake')
    driver.write_text(text)
    return project


def verify(log, cold, unused, drive, crossroads=False, sloped=False):
    witness = 'X' if crossroads else 'SLOPE'

    def read(label):
        return [json.loads(row) for row in re.findall(rf'^JS: {witness} {label} (\[.*\])$', log, re.M)]

    tick = 0
    if cold:
        tick = int(re.search(r'LOADED (\d+)', log)[1])
        assert 90 <= tick <= 130 and not read('EDIT')
    else:
        assert read('EDIT') == [[1, 1, 1]], log[-600:]
        rejected = 6 if sloped else 5 if crossroads else 3
        assert log.count(f'JS: {witness} REJECT ') == rejected, log[-600:]
    if crossroads:
        assert log.count('JS: X OPT IN') == 1
    mouths = 36 if crossroads else 27
    seam = 12 if sloped else 9
    assert read('CLEAR') == ([[150, mouths, seam]] if cold else [[20, mouths, seam], [150, mouths, seam]])
    if sloped:
        gaps = read('GAP')
        assert [tick for tick, _, _ in gaps] == ([150] if cold else [20, 150]), gaps
        assert all(.149 <= lo <= hi <= .151 for _, lo, hi in gaps), gaps
    assert re.findall(rf'{witness} CONTACT (\d+)', log) == ['316'], log[-1600:]
    rows = [json.loads(row) for row in re.findall(r'^JS: ROAD (\[.*\])$', log, re.M)]
    rows = [row for row in rows if tick < row[0] <= 450]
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


def check_crossroads_paint(path):
    """Look across both side roads as the car approaches the level X."""
    from PIL import Image
    with Image.open(path) as image:
        red = image.convert("RGB").getchannel("R")
    w = red.width
    # At frame 90 these mirrored bands are within the junction mouths,
    # between the centre patch of asphalt and the outer spline meshes.
    for fraction in (.35, .65):
        x = int(w*fraction)
        lane = red.crop((x, int(.211*w), x+1, int(.219*w)))
        lo, hi = lane.getextrema()
        assert hi - lo > 50, (path, "missing centre line", fraction, lo, hi)
    # The T keeps an edge opposite its stem. A crossroads must have open
    # asphalt here. Checking only the two centre lines misses a stray bar.
    for fraction in (.37, .63):
        x = int(w*fraction)
        clear = red.crop((x, int(.219*w), x+1, int(.225*w)))
        assert clear.getextrema()[1] < 55, (path, "bar across approach", fraction)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--drive', choices=('through','left','right'), required=True)
    parser.add_argument('--crossroads', action='store_true', help='use a four-arm crossroads')
    parser.add_argument('--sloped', action='store_true', help='slope the crossroads deck')
    args = parser.parse_args()
    if args.sloped and not args.crossroads:
        parser.error('--sloped requires --crossroads')
    build = args.build.resolve()
    route = dict(drive=args.drive, crossroads=args.crossroads, sloped=args.sloped)
    main(build, args.out.resolve(), prepare=partial(prepare, build=build, **route),
         verify=partial(verify, **route), check_image=check_image)
    if args.crossroads and not args.sloped and args.drive == 'through':
        for api in ('opengl', 'vulkan'):
            for size in ('1280x720', '1920x1080'):
                check_crossroads_paint(args.out / f'{api}{size}-90.png')
