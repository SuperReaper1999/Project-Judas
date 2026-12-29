// The four rows turn independently when the lead walker detects its end rail.
// Use the actual motor position and an ordinary overlap query at each step.
import {world} from 'judas';

export const properties = {cargo:{type:'number',default:16}};

export default class {
    constructor({properties}) {
        this.props = properties;
        this.state = {tick:0, directions:[1,-1,1,-1], turns:0, pushes:0, queries:0};
    }
    start() {
        this.walkers = Array.from({length:32}, (_,i)=>world.entity(String(2000+i)));
        this.cargo = Array.from({length:this.props.cargo}, (_,i)=>world.entity(String(4000+i)));
    }
    restore() { this.start(); }
    fixedUpdate() {
        const s = this.state;
        ++s.tick;
        for (let row=0; row<4; ++row) {
            const right = s.directions[row]>0;
            const p = this.walkers[8*row+(right?7:0)].transform.position;
            const nearby = world.overlap({x:p.x-.65,y:p.y+.1,z:p.z-.15},
                                         {x:p.x+.65,y:p.y+.5,z:p.z+.15});
            ++s.queries;
            if (nearby.some(hit=>hit.id===(right?'3001':'3000'))) {
                s.directions[row] *= -1;
                ++s.turns;
            }
            for (let i=8*row; i<8*row+8; ++i) {
                const motor = this.walkers[i].character;
                motor.velocity = {x:s.directions[row]*(1+.08*row),y:motor.velocity.y,z:0};
            }
        }
        // Stagger the impulses so the pens always have rolling cargo. The
        // walled bins, terrain and other spheres provide the only support.
        for (let i=s.tick%12; i<this.cargo.length; i+=12) {
            const sign = (Math.floor(s.tick/48)+i)%2 ? 1 : -1;
            this.cargo[i].applyImpulse({x:sign*.42,y:.06,z:sign*.11});
            ++s.pushes;
        }
        if (s.tick%60===0) {
            const particles = world.entity('2100').particleStats;
            console.log('MARKET_WORK '+JSON.stringify({
                tick:s.tick,turns:s.turns,queries:s.queries,pushes:s.pushes,
                cargo:this.cargo.length,awake:this.cargo.filter(b=>!b.sleeping).length,
                rolling:this.cargo.filter(b=>Math.abs(b.velocity.x)>.05).length,
                snapshotBodies:particles.snapshotBodies,snapshotTriangles:particles.snapshotTriangles,
                geometryUploads:particles.geometryUploads,queryFailures:particles.queryFailures,
                diagnostic:particles.diagnostic,
                first:this.cargo[0].transform.position,walker:this.walkers[0].transform.position
            }));
        }
    }
}
