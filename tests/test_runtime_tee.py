"""Drive an explicitly reconnected runtime T with no ground under any arm."""
import json
from pathlib import Path
import re
import sys

from test_runtime_grade import main
from test_runtime_road import prepare as road_fixture


def prepare(out, unused, stem=False):
    project=road_fixture(out)
    driver=project.parent/'Assets/Scripts/workshop.js'
    text=driver.read_text().replace('(pos.z < -5 && pos.z > -37 ? -.09 : 0)','0')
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
            for(const bad of [{x:-20,y:0,z:-10},{x:24,y:2,z:-10},{x:24,y:0,z:-10,bank:2}]){
                const points=this.tee(-10);
                points[3]=bad;
                try{road.setRoad(points,7,{junction:"T"});}catch(e){rejected++;}
            }
            try{road.setRoad(this.tee(-10),7,{junction:"T",landscape:"2"});}catch(e){rejected++;}
            try{road.setRoad(this.tee(-10),7,{junction:"X"});}catch(e){rejected++;}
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
    if stem:
        # Rotate the assembly so the same workshop vehicle enters the third
        # mouth. Extend its outer anchor past the start and brake inside the T.
        text=text.replace(
            '{x:24,y:0,z:-10},{x:-14,y:0,z:-70}];',
            '{x:57,y:0,z:-10},{x:-14,y:0,z:-70}].map(p=>({x:-24-p.z,y:0,z:p.x-25}));')
        text=text.replace('physics.raycast({x,y:3,z}', 'physics.raycast({x:-24-z,y:3,z:x-25}')
        text=text.replace("input.held('vehicle_brake')", "pos.z < -30")
    text=text.replace('        if(this.state.t%15===0)', """        if(this.state.t>=135 && this.state.t<=450){
            if(wheelsOf(car).filter(w=>w.wheel.state.contact).length===4)
                this.state.supported=(this.state.supported??0)+1;
            if(this.state.t===450)console.log("CONTACT "+this.state.supported);
        }
        if(this.state.t%15===0)""")
    driver.write_text(text)
    return project


def verify(log,cold,unused,stem=False):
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
    assert re.findall(r'CONTACT (\d+)',log)==['316']
    rows=[json.loads(row) for row in re.findall(r'ROAD (\[.*?\])',log)]
    rows=[r for r in rows if tick<r[0]<=450]
    assert [r[0] for r in rows]==list(range((tick//15+1)*15,451,15))
    assert all(r[4]==4 and .65<r[2]<.95 for r in rows),rows
    assert rows[0][3]>-1 and rows[-1][3]<-32,rows
    if stem:
        assert rows[-1][3]<-32 and min(r[3] for r in rows)>-42,rows
    return rows


def check_image(path):
    from PIL import Image
    with Image.open(path) as image:
        world=image.convert('RGB').resize((160,90)).crop((0,25,160,90))
    colours=world.getcolors(160*90)
    assert sum(n for n,(r,g,b) in colours if g>max(50,2*r) and 2*r<b<1.3*g)>30,path
    assert sum(n for n,(r,g,b) in colours if 10<r<35 and r<=g<=b<40)>500,path


if __name__=='__main__':
    stem="--stem" in sys.argv
    from functools import partial
    main(Path(sys.argv[1]).resolve(),Path(sys.argv[2]).resolve(),
         prepare=partial(prepare,stem=stem),verify=partial(verify,stem=stem),check_image=check_image)
