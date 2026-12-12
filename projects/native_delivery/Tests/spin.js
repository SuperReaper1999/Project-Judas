import {world} from 'judas';
export default class {
    constructor({entity}) {
        this.body = entity;
        this.state = {ticks:0};
    }
    fixedUpdate(dt) {
        const parcel = world.entity('4003');
        const center = parcel.centerOfMass;
        const prior = this.body.angularVelocity.z;
        const rate = parcel.sleeping ? 0 : this.body.mass / 100;
        this.state.ticks += 1;
        this.body.angularVelocity = {x:0,y:0,z:prior + rate * dt + center.y};
    }
}
