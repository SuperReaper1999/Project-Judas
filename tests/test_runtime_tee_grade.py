"""Grade a runtime T on one painted tile and reload both owners from a save."""
from functools import partial
import json
from pathlib import Path
import re
import subprocess
import sys

from test_runtime_grade import main
from test_runtime_road import ROOT
from test_runtime_tee import check_image, prepare as tee_fixture


def install_tiles(project, build, tiles):
    original = (ROOT / 'projects/vehicle_v2_workshop/Scenes/workshop.judas').read_text()
    tile_template = re.search(r'^object 50 .*?^end\n', original, re.M | re.S)[0]
    source_template = (project.parent / 'Authoring/offroad.judasterrain2').read_text()
    asset_template = project.parent / 'Assets/Terrain/offroad.judasterrain'
    meta_template = asset_template.with_suffix('.judasterrain.judasmeta').read_text()
    original_id = re.search(r'id "([a-f0-9]+)"', meta_template)[1]
    assets_by_row = {}
    objects = []
    for owner, x, centre_z in tiles:
        if centre_z not in assets_by_row:
            asset_id = f'{owner:032x}' if assets_by_row else original_id
            name = f'offroad-{owner}' if assets_by_row else 'offroad'
            source = project.parent / f'Authoring/{name}.judasterrain2'
            asset = asset_template.with_name(f'{name}.judasterrain')
            terrain = json.loads(source_template)
            terrain['spacing'] = 2
            terrain['layerSurfaces'] = ['soil', 'gravel', 'rock', 'sand']
            for i in range(len(terrain['heights'])):
                z = centre_z + terrain['spacing'] * (i // terrain['samplesX'] - (terrain['samplesZ'] - 1) / 2)
                if z >= 0:
                    terrain['heights'][i], terrain['weights'][i] = .35, [.8, .1, .1, 0]
                elif z <= -22:
                    terrain['heights'][i], terrain['weights'][i] = -.15, [.1, .75, .15, 0]
                else:
                    terrain['heights'][i], terrain['weights'][i] = 1, [.1, .1, .8, 0]
            source.write_text(json.dumps(terrain))
            subprocess.run([build / 'judas_terrain_author', 'v2-pack', source, asset], check=True)
            asset.with_suffix('.judasterrain.judasmeta').write_text(meta_template.replace(original_id, asset_id))
            assets_by_row[centre_z] = asset_id
        tile = tile_template.replace('object 50 ', f'object {owner} ', 1)
        tile = tile.replace('position 62 0 -25', f'position {x} -0.5 {centre_z}')
        objects.append(tile.replace(original_id, assets_by_row[centre_z]))
    scene = project.parent / 'Scenes/workshop.judas'
    scene.write_text(scene.read_text().replace('object 2 "', ''.join(objects) + 'object 2 "'))


def prepare(out, unused, build):
    project = tee_fixture(out, unused)
    install_tiles(project, build, [(50, -10, -18)])

    driver = project.parent / 'Assets/Scripts/workshop.js'
    text = driver.read_text().replace('    start(){', '''    bed(x,z){
        const hit=physics.raycast({x,y:4,z},{x:0,y:-1,z:0},10,{ignored:[world.entity('2')]});
        if(hit?.entityId!=='50')throw Error("missing landscape");
        return [hit.point.y,hit.surface];
    }
    beds(){
        return [[-14,-8],[-14,-26],[18,-10],[18,-4],[44,-10]].map(p=>this.bed(p[0],p[1]));
    }
    start(){
        const ground=world.entity('50').terrain;
        const original=JSON.stringify(this.beds());
        const revision=ground.state.revision;''').replace('        this.setup();\n    }', '''        if(ground.state.revision!==revision || JSON.stringify(this.beds())!==original)
            throw Error("implicit grading");
        console.log("OPT IN "+original);
        this.setup();
    }''', 1)
    first = text.index('        if(this.state.t===20)')
    last = text.index('        const car=world.entity', first)
    text = text[:first] + '''        const t=this.state.t;
        const road=world.entity('2').terrain;
        const ground=world.entity('50').terrain;
        const grade={junction:"T",landscape:"50",shoulder:3,clearance:.15};
        // Queue paint after the cold launcher's frame-2 load point.
        if(t===8){
            const revision=ground.state.revision;
            if(!ground.surfaceBrush({x:18,y:.5,z:-10},{kind:'paint',radius:4,strength:1,layer:3}) ||
               road.setRoad(this.tee(-10),7,grade)!==false || road.state.revision!==1 ||
               ground.state.revision!==revision)throw Error("busy grade published");
            console.log("BUSY REJECT");
        }
        if(t===20){
            const before=this.beds();
            const revision=ground.state.revision;
            if(!road.setRoad(this.tee(-10),7,grade) || road.state.revision!==2 ||
               ground.state.revision!==revision+1)throw Error("grade publication");
            console.log("BEFORE GRADE "+JSON.stringify(before));
            const after=JSON.stringify(this.beds());
            const extent=this.tee(-10);
            extent[3].x=51;
            const low=this.tee(-10).map(p=>({...p,y:-20}));
            const bank=this.tee(-10);
            bank[3].bank=2;
            for(const [points,options] of [[extent,grade],[low,grade],[bank,grade],
                [this.tee(-10),{...grade,shoulder:0}],
                [this.tee(-10),{...grade,neighbour:'50'}],
                [this.tee(-10),{junction:'T',shoulder:3}]]){
                let reason='';
                try{road.setRoad(points,7,options);}catch(e){reason=e.message;}
                if(!reason || road.state.revision!==2 || ground.state.revision!==revision+1 ||
                   JSON.stringify(this.beds())!==after || !this.deck(23,-10) || this.deck(44,-10))
                    throw Error("partial grade publication");
                console.log("GRADE REJECT "+reason);
            }
        }
        if(t===20 || t===150){
            if(this.deck(-6,-5)||!this.deck(-6,-12))throw Error("stale road after regrade");
            let hits=0;
            for(const across of [-3,0,3]){
                for(const offset of [-.05,0,.05]){
                    for(const [x,z] of [[-14+across,-1+offset],[-14+across,-19+offset],[-5+offset,-10+across]]){
                        const [height]=this.bed(x,z);
                        if(!this.deck(x,z) || Math.abs(height+.15)>.001)throw Error("blocked or ungraded mouth");
                        hits++;
                    }
                }
            }
            console.log("GRADED "+JSON.stringify([t,hits,...this.beds()]));
        }
''' + text[last:]
    text = text.replace('w=>w.wheel.state.contact',
                        "w=>w.wheel.state.contact && w.wheel.state.contactEntityId==='2'")
    driver.write_text(text)
    return project


def verify(log, cold, unused):
    def read(label):
        return [json.loads(row) for row in re.findall(r'^JS: ' + label + r' (\[.*\])$', log, re.M)]

    [opt_in] = read('OPT IN')
    assert abs(opt_in[0][0]-.5)<.001 and opt_in[2][1]=='rock', opt_in
    tick = 0
    if cold:
        tick = int(re.search(r'LOADED (\d+)', log)[1])
        assert 90<=tick<=130 and 'BEFORE GRADE ' not in log and 'BUSY REJECT' not in log
    else:
        [before] = read('BEFORE GRADE')
        assert before[0][0]>.4 and before[1][0]<-.6 and before[2][1]=='sand', before
        assert 'BUSY REJECT' in log
        rejected = re.findall(r'^JS: GRADE REJECT (.+)$', log, re.M)
        assert len(rejected)==6, rejected
        assert 'entire road and shoulder' in rejected[0] and 'height limits' in rejected[1], rejected
        assert 'zero bank' in rejected[2] and 'No terrain changes' in rejected[3], rejected
    grades = read('GRADED')
    assert [row[:2] for row in grades]==([[150,27]] if cold else [[20,27],[150,27]]), grades
    for _, _, cut, fill, painted, shoulder, outside in grades:
        assert all(abs(h+.15)<.001 for h, _ in (cut,fill,painted)), grades
        assert [cut[1],fill[1],painted[1]]==['rock','gravel','sand'], grades
        assert -.14<shoulder[0]<.4 and shoulder[1]=='rock' and outside==opt_in[4], grades

    assert re.findall(r'CONTACT (\d+)', log)==['316']
    rows = [row for row in read('ROAD') if tick<row[0]<=450]
    assert [row[0] for row in rows]==list(range((tick//15+1)*15,451,15)), rows
    assert all(abs(x+14)<.1 and .65<y<.95 and wheels==4 for _,x,y,_,wheels in rows), rows
    assert rows[-1][3]<-32, rows
    return rows


if __name__ == '__main__':
    build, out = (Path(value).resolve() for value in sys.argv[1:])
    main(build, out, prepare=partial(prepare, build=build), verify=verify, check_image=check_image)
