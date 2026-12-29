// Scale the moving Market Courtyard overlap workload. The remaining
// kinematic targets have no controller. Report once after the timed route.
import {world} from 'judas';

export default class {
    constructor({entity}) {
        this.entity = entity;
        this.state = {tick:0, seen:0, pick:''};
    }
    fixedUpdate() {
        const id = Number(this.entity.id);
        const dir = Math.floor(this.state.tick/30)%2 === 0 ? 1 : -1;
        this.entity.setKinematicVelocity(
            {x:dir*(id%2 ? .36 : -.36), y:0, z:dir*(id%3-1)*.22}, {x:0,y:0,z:0});
        const p = this.entity.transform.position, w = 7 + id%15;
        const hits = world.overlap({x:p.x-w,y:-2,z:p.z-w}, {x:p.x+w,y:3,z:p.z+w});
        this.state.tick++;
        this.state.seen += hits.length;
        this.state.pick = hits.length ? hits[0].id : '';
        if (this.state.tick === 301)
            console.log('OBSERVATIONS '+JSON.stringify([id,this.state.seen,this.state.pick]));
    }
    presentationUpdate() {
        if (String(this.entity.id) === '10')
            world.setView({position:{x:0,y:16,z:18}, rotation:{x:-.35,y:0,z:0,w:.93675}},60);
    }
}
