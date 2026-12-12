// Exercise the original Audio Lab helper module in the exported player.
import {axis, rotate} from './math.js';
export const properties = {forward:{type:'boolean',default:true}, rate:{type:'number',default:1}};
export default class {
    constructor({entity,properties}) {
        this.entity = entity;
        this.properties = properties;
        this.state = {angle:0};
    }
    fixedUpdate(dt) {
        const planar = this.entity.body2D;
        if (planar) throw new Error('expected spatial observer');
        const forward = this.properties.forward, step = dt * this.properties.rate;
        this.state.angle += forward ? step : -step;
        const spin = axis({x:0,y:0,z:1},this.state.angle);
        const dir = rotate(spin,{x:1,y:0,z:0});
        this.entity.velocity = {x:dir.x,y:dir.y,z:dir.z};
    }
}
