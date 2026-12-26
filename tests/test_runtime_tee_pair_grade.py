"""Grade a level T across a painted tile seam and drive across it after save/load."""
from functools import partial
import json
from pathlib import Path
import re
import sys

from test_runtime_grade import main
from test_runtime_tee import check_image, prepare as tee_fixture
from test_runtime_tee_grade import install_tiles


def prepare(out, unused, build):
    project = tee_fixture(out, unused)
    # The north/south seam crosses the through road at z = -18. A third tile
    # touches the north tile on the east but is outside the selected pair.
    install_tiles(project, build, [(50, -10, 46), (51, -10, -82), (52, 118, 46)])
    driver = project.parent / 'Assets/Scripts/workshop.js'
    text = driver.read_text().replace('    start(){', '''    bed(x,z,owner){
        const ignored=[world.entity('2'),...['50','51','52'].filter(id=>id!==owner).map(id=>world.entity(id))];
        const hit=physics.raycast({x,y:4,z},{x:0,y:-1,z:0},10,{ignored});
        if(hit?.entityId!==owner)throw Error("missing selected landscape "+owner);
        return hit;
    }
    beds(){
        return [[-14,-8,'50'],[-14,-26,'51'],[-14,-18,'50'],[-14,-18,'51'],
                [18,-4,'50'],[58,-10,'52']].map(p=>this.bed(p[0],p[1],p[2]));
    }
    revisions(){
        return ['2','50','51','52'].map(id=>world.entity(id).terrain.state.revision);
    }
    snapshot(){
        return JSON.stringify([this.revisions(),this.beds().map(h=>[h.bodyId,h.point.y,h.surface]),
                               this.deck(-6,-5),this.deck(-6,-12),this.deck(44,-10)]);
    }
    reject(points,options,expected){
        const before=this.snapshot();
        let reason='';
        try{world.entity('2').terrain.setRoad(points,7,options);}catch(e){reason=e.message;}
        if(!reason.includes(expected) || this.snapshot()!==before)throw Error("partial paired grade: "+reason);
        console.log("PAIR REJECT "+reason);
    }
    start(){''').replace(
        'physics.raycast({x,y:3,z},{x:0,y:-1,z:0},5)',
        "physics.raycast({x,y:3,z},{x:0,y:-1,z:0},5,{ignored:['50','51','52'].map(id=>world.entity(id))})")
    first = text.index('        if(this.state.t===20)')
    last = text.index('        const selected=', first)
    text = text[:first] + '''        const t=this.state.t;
        const road=world.entity('2').terrain;
        const north=world.entity('50').terrain,south=world.entity('51').terrain;
        const grade={junction:'T',landscape:'51',neighbour:'50',shoulder:3,clearance:.15};
        const paint={kind:'paint',radius:4,strength:1,layer:3};
        const raise={kind:'raise',radius:4,strength:.1};
        const seam={x:-14,y:.5,z:-18};
        const bump={x:-4,y:.5,z:-18};
        if(t===8){
            if(!north.surfaceBrush(seam,paint))throw Error("busy neighbour setup");
            const before=this.snapshot();
            if(road.setRoad(this.tee(-10),7,grade)!==false || this.snapshot()!==before)
                throw Error("busy neighbour published");
            console.log("PAIR BUSY");
        }
        if(t===20){
            this.reject(this.tee(-10),grade,"paint differs along the shared edge");
            if(!south.surfaceBrush(seam,paint) || !north.surfaceBrush(bump,raise))
                throw Error("seam mismatch setup");
        }
        if(t===40){
            this.reject(this.tee(-10),grade,"Shared edge heights differ");
            if(!south.surfaceBrush(bump,raise))throw Error("seam height repair setup");
        }
        if(t===65){
            this.reject(this.tee(-10),{junction:'T',landscape:'51'},"entire road and shoulder");
            this.reject(this.tee(-10),{...grade,neighbour:'52'},"share a full edge");
            this.reject(this.tee(-10),{...grade,landscape:'50',neighbour:'52'},"entire road and shoulder");
            this.reject(this.tee(-10),{...grade,neighbour:'51'},"Invalid grading owner");
            this.reject(this.tee(-10),{junction:'T',neighbour:'50'},"Invalid grading owner");
            const extent=this.tee(-10);
            extent[3].x=51;
            this.reject(extent,grade,"entire road and shoulder");
            const before=this.beds().map(h=>[h.point.y,h.surface]);
            const revisions=this.revisions();
            if(!road.setRoad(this.tee(-10),7,grade))throw Error("paired grade failed");
            console.log("PAIR EDIT "+JSON.stringify([this.revisions().map((v,i)=>v-revisions[i]),before]));
            const northOnly=this.tee(-10).map(p=>({...p,y:.4,z:p.z+60}));
            this.reject(northOnly,grade,"Only one tile changes");
        }
        if(t===65 || t===150){
            if(this.deck(-6,-5)||!this.deck(-6,-12))throw Error("stale road after regrade");
            let mouths=0,seamHits=0;
            for(const across of [-3,0,3])for(const offset of [-.05,0,.05]){
                for(const [x,z] of [[-14+across,-1+offset],[-14+across,-19+offset],[-5+offset,-10+across]]){
                    if(!this.deck(x,z) || Math.abs(this.bed(x,z,z<-18?'51':'50').point.y+.15)>.001)
                        throw Error("ungraded paired mouth");
                    mouths++;
                }
                const x=-14+across,z=-18+offset;
                if(!this.deck(x,z) || Math.abs(this.bed(x,z,z<-18?'51':'50').point.y+.15)>.001)
                    throw Error("ungraded tile seam");
                seamHits++;
            }
            console.log("PAIR CLEAR "+JSON.stringify([t,mouths,seamHits,this.beds().map(h=>[h.point.y,h.surface])]));
        }
        const car=world.entity('100'), pos=car.transform.position;
        const wheels=wheelsOf(car).map(w=>w.wheel.state);
        const supported=wheels.filter(w=>w.contact && w.contactEntityId==='2').length;
        if(t>=135 && t<=450 && supported===4){
            this.state.supported=(this.state.supported??0)+1;
            const northContacts=wheels.filter(w=>w.point.z>=-18).length;
            if(northContacts===4)this.state.lastNorth=t;
            else if(northContacts>0){
                this.state.seamTicks=(this.state.seamTicks??0)+1;
            }else if(!this.state.firstSouth)this.state.firstSouth=t;
        }
        if(t===450)console.log("JOIN "+JSON.stringify([this.state.supported,this.state.lastNorth,
                                                      this.state.seamTicks,this.state.firstSouth]));
        if(t%15===0)console.log("ROAD "+JSON.stringify([t,pos.x,pos.y,pos.z,supported]));
''' + text[last:]
    driver.write_text(text)
    return project


def verify(log, cold, unused):
    def read(label):
        return [json.loads(row) for row in re.findall(r'^JS: ' + label + r' (\[.*\])$', log, re.M)]

    tick = 0
    if cold:
        tick = int(re.search(r'LOADED (\d+)', log)[1])
        assert 90 <= tick <= 130 and 'PAIR EDIT ' not in log and 'PAIR BUSY' not in log
    else:
        [[revisions, before]] = read('PAIR EDIT')
        assert revisions == [1, 1, 1, 0] and 'PAIR BUSY' in log, (revisions, log)
        assert before[0][0] > .4 and before[1][0] < -.6 and before[2] == before[3], before
        assert before[2][1] == 'sand', before
        assert log.count('JS: PAIR REJECT ') == 9, log
    clear = read('PAIR CLEAR')
    assert [row[:3] for row in clear] == ([[150, 27, 9]] if cold else [[65, 27, 9], [150, 27, 9]]), clear
    for _, _, _, (cut, fill, north, south, shoulder, third) in clear:
        assert all(abs(height + .15) < .001 for height, _ in [cut, fill, north, south]), clear
        assert north == south and [cut[1], fill[1], north[1]] == ['rock', 'gravel', 'sand'], clear
        assert -.14 < shoulder[0] < .4 and third == [.5, 'rock'], clear

    [join] = read('JOIN')
    supported, last_north, seam_ticks, first_south = join
    assert supported == 316 and seam_ticks > 0 and 135 < last_north < first_south < 450, join
    assert last_north + seam_ticks + 1 == first_south, join
    rows = [row for row in read('ROAD') if tick < row[0] <= 450]
    assert [row[0] for row in rows] == list(range((tick//15+1)*15,451,15)), rows
    assert all(abs(x+14) < .1 and .65 < y < .95 and wheels == 4 for _, x, y, _, wheels in rows), rows
    assert rows[0][3] > -16 and rows[-1][3] < -32, rows
    rows[-1] += join
    return rows


if __name__ == '__main__':
    build, out = (Path(value).resolve() for value in sys.argv[1:])
    main(build, out, prepare=partial(prepare, build=build), verify=verify, check_image=check_image)
