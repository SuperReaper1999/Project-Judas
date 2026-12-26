"""Drive and turn on an explicitly reconnected runtime T with no ground below."""
import argparse
from functools import partial
import json
from pathlib import Path
import re

from test_runtime_grade import main
from test_runtime_road import prepare as road_fixture


def turn_driver(text, direction):
    # The rotated T is centred at (-14, -39), with mouths nine metres out.
    # Ease off before the corner, then steer into the selected arm. The
    # heading correction follows its centreline on departure.
    controls = f"""        const direction={direction};
        const q=car.transform.rotation;
        const forwardX=-2*(q.x*q.z+q.w*q.y);
        const forwardZ=2*(q.x*q.x+q.y*q.y)-1;
        const heading=Math.atan2(direction*forwardX,-forwardZ);
        const exitDistance=direction*(pos.x+14);
        const inTurn=pos.z < -34 || exitDistance > 1;
        const exitHeading=Math.PI/2-.22*(pos.z+39);
        let steer=0;
        if(inTurn){{
            const correction=Math.max(-1,Math.min(1,2*(exitHeading-heading)));
            steer=-direction*(heading<1.3 && exitDistance<6?1:correction);
        }}
        const brake=pos.z < -29 && exitDistance<7 && vehicleForwardSpeed(car)>5.5;
"""
    return (text.replace('        const support=', controls + '        const support=')
                .replace('pos.z,support]', 'pos.z,support,steer,forwardX,forwardZ,car.velocity.x,car.velocity.z]'))


def prepare(out, unused, stem=False, turn=None):
    project=road_fixture(out)
    driver=project.parent/'Assets/Scripts/workshop.js'
    text=driver.read_text().replace('(pos.z < -5 && pos.z > -37 ? -.09 : 0)', 'steer' if turn else '0')
    text=text.replace("    start(){", """    tee(z){
        return [{x:-14,y:0,z},{x:-14,y:0,z:z-9},
                {x:-14,y:0,z:32},{x:24,y:0,z:-10},{x:-14,y:0,z:-70}];
    }
    deck(x,z){
        return physics.raycast({x,y:3,z},{x:0,y:-1,z:0},5)?.entity?.id==='2';
    }
    start(){""").replace('road.setRoad([{x:-14,y:0,z:21},{x:-14,y:0,z:-10}],7);',
        'road.setRoad(this.tee(-7),7,{junction:"T"});')
    a=text.index('        if(this.state.t===20)')
    b=text.index('        const car=world.entity',a)
    text=text[:a]+"""        if(this.state.t===20){
            const road=world.entity('2').terrain;
            if(!this.deck(-6,-5)||this.deck(-6,-12))throw Error("initial mouth");
            road.setRoad(this.tee(-10),7,{junction:"T"});
            let rejected=0;
            for(const bad of [{x:-20,y:0,z:-10},{x:24,y:8,z:-10},{x:24,y:0,z:-10,bank:2}]){
                const points=this.tee(-10);
                points[3]=bad;
                try{road.setRoad(points,7,{junction:"T"});}catch(e){rejected++;}
            }
            try{road.setRoad(this.tee(-10),7,{junction:"T",landscape:"2"});}catch(e){rejected++;}
            try{road.setRoad(this.tee(-10),7,{junction:"Roundabout"});}catch(e){rejected++;}
            console.log("MOVED "+JSON.stringify([road.state.revision,rejected]));
        }
        if(this.state.t===20 || this.state.t===150){
            if(this.deck(-6,-5)||!this.deck(-6,-12)||!this.deck(23,-10))throw Error("stale or missing road");
            let hits=0;
            for(const across of [-3,0,3]){
                for(const offset of [-.05,0,.05]){
                    if(this.deck(-14+across,-1+offset))hits++;
                    if(this.deck(-14+across,-19+offset))hits++;
                    if(this.deck(-5+offset,-10+across))hits++;
                }
            }
            console.log("MOUTHS "+JSON.stringify([this.state.t,hits]));
        }
"""+text[b:]
    if stem or turn:
        # Rotate the assembly so the same workshop vehicle enters the third
        # mouth. Extend its outer anchor past the start.
        text=text.replace(
            '{x:24,y:0,z:-10},{x:-14,y:0,z:-70}];',
            '{x:57,y:0,z:-10},{x:-14,y:0,z:-70}].map(p=>({x:-24-p.z,y:0,z:p.x-25}));')
        text=text.replace('physics.raycast({x,y:3,z}', 'physics.raycast({x:-24-z,y:3,z:x-25}')
    if stem:
        text=text.replace("input.held('vehicle_brake')", "pos.z < -30")
    text=text.replace('        if(this.state.t%15===0)', """        const support=wheelsOf(car).filter(w=>{
            const state=w.wheel.state;
            return state.contact && state.contactEntityId==='2';
        }).length;
        if(this.state.t>=135 && this.state.t<=450){
            if(support===4)this.state.supported=(this.state.supported??0)+1;
            if(this.state.t===450)console.log("CONTACT "+this.state.supported);
        }
        if(this.state.t%15===0)""").replace('pos.z,wheelsOf(car).filter(w=>w.wheel.state.contact).length',
                                            'pos.z,support')
    if turn:
        # Start in the overlap of the original and moved stems, with enough
        # time to drive out past the crossbar mouth.
        scene=project.parent/'Scenes/workshop.judas'
        scene.write_text(scene.read_text().replace('position -14 1 12', 'position -14.65 1 -18'))
        text=turn_driver(text, -1 if turn == 'left' else 1).replace("input.held('vehicle_brake')", 'brake')
    driver.write_text(text)
    return project


def verify_turn(rows, turn):
    direction = -1 if turn == 'left' else 1
    # Enter from beyond the stem mouth (z = -30) with no steering. Demand a
    # sustained, aligned departure at least two metres past the chosen mouth.
    approach = [row for row in rows if abs(row[1]+14)<1 and -30<row[3]<-23
                and row[5]==0 and row[7]<-.95 and row[9]<-2]
    assert approach, rows
    assert any(t>approach[-1][0] and direction*steer<-.5 and direction*fx>.25 and fz<-.25
               for t, _, _, _, _, steer, fx, fz, _, _ in rows), rows
    departure = [row for row in rows if direction*(row[1]+14)>11 and abs(row[3]+39)<2
                 and direction*row[6]>.95 and direction*row[8]>2]
    assert len(departure)>=2 and rows[-len(departure):]==departure, rows
    assert direction*(departure[-1][1]-departure[0][1])>2, departure


def verify(log,cold,unused,stem=False,turn=None):
    tick=0
    if cold:
        tick=int(re.search(r'LOADED (\d+)',log)[1])
        # The launcher starts the original scene before LOAD_SLOT at frame 2.
        # The saved (moved) T must replace it without another scripted build.
        assert 90<=tick<=130 and 'MOVED ' not in log
        assert log.count('CREATED ')==1 and log.index('CREATED 1')<log.index('LOADED ')
    else:
        assert 'CREATED 1' in log and 'MOVED [2,5]' in log,log[-600:]
    assert re.findall(r'MOUTHS (\[.*?\])',log)==(['[150,27]'] if cold else ['[20,27]','[150,27]'])
    support=re.findall(r'CONTACT (\d+)',log)
    assert support==['316'], (support, log[-2500:])
    rows=[json.loads(row) for row in re.findall(r'ROAD (\[.*?\])',log)]
    rows=[r for r in rows if tick<r[0]<=450]
    assert [r[0] for r in rows]==list(range((tick//15+1)*15,451,15))
    assert all(r[4]==4 and .65<r[2]<.95 for r in rows),rows
    if turn:
        assert rows[0][3]>-23, rows
        verify_turn(rows, turn)
    else:
        assert rows[0][3]>-1 and rows[-1][3]<-32,rows
        if stem:
            assert min(r[3] for r in rows)>-42,rows
    return rows


def check_image(path):
    from PIL import Image
    with Image.open(path) as image:
        world=image.convert('RGB').resize((160,90)).crop((0,25,160,90))
    colours=world.getcolors(160*90)
    assert sum(n for n,(r,g,b) in colours if g>max(50,2*r) and 2*r<b<1.3*g)>30,path
    assert sum(n for n,(r,g,b) in colours if 10<r<35 and r<=g<=b<40)>500,path


# Across the screen the 12 cm lines can be subpixel. A single lucky frame
# and even perfect tyre contact used to miss full on/off flashes.
MARKING_FRAMES = range(126, 150)


def check_markings(paths):
    from PIL import Image
    arms = {.22: [], .78: []}
    for path in paths:
        with Image.open(path) as image:
            # Both arms, clear of the HUD, car and longitudinal approach.
            w = image.width
            for fraction, peaks in arms.items():
                x = int(fraction * w)
                column = image.crop((x, int(.166 * w), x+1, int(.24 * w))).convert("RGB")
                peaks.append(column.getextrema()[0][1])
    # On this fixture sky and asphalt are <= 31, a full paint sample ~233.
    # Require visible coverage throughout and no half-contrast flashes.
    for fraction, peaks in arms.items():
        jump = max(abs(a-b) for a,b in zip(peaks, peaks[1:]))
        assert min(peaks) > 45 and jump < 100, (paths[0], fraction, peaks)
        print(paths[0].name, "arm", fraction, "paint peak range", min(peaks), max(peaks), "max jump", jump)


if __name__=='__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('out', type=Path)
    manoeuvre = parser.add_mutually_exclusive_group()
    manoeuvre.add_argument('--stem', action='store_true', help='brake inside the T')
    manoeuvre.add_argument('--turn', choices=('left', 'right'), help='turn from the stem')
    args = parser.parse_args()
    main(args.build.resolve(),args.out.resolve(),
         prepare=partial(prepare,stem=args.stem,turn=args.turn),
         verify=partial(verify,stem=args.stem,turn=args.turn),check_image=check_image,
         extra_frames=MARKING_FRAMES if args.stem else ())
    if args.stem:
        for api in ("opengl", "vulkan"):
            for size in ("1280x720", "1920x1080"):
                check_markings([args.out / f"{api}{size}-{i}.png" for i in MARKING_FRAMES])
