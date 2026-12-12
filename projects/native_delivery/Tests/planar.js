import {world} from 'judas';
export default class {
    constructor({entity}) { this.entity=entity; this.state={ticks:0}; }
    fixedUpdate() {
        const body=this.entity.body2D;
        if(!body||body.kind!=='capsule'||!body.lockRotation)throw new Error('expected locked capsule');
        const box=world.entity('200').body2D;
        if(!box||box.kind!=='box'||box.oneWay)throw new Error('expected solid platform');
        const radius=body.radius, halfHeight=body.vertices[1].y;
        const speed=radius+halfHeight+box.vertices.length+box.vertices[1].x;
        const n=body.normal;
        this.state.ticks+=1;
        this.entity.velocity={x:speed*n.z,y:0,z:-speed*n.x};
    }
}
