import {physics, world, input, scenes} from 'judas';

export default class Probe {
    constructor({entity}) {
        this.owner = entity;
        this.state = {tick: 0};
    }

    uiUpdate() {
        if (input.pressed('jump')) scenes.load('Scenes/Patrol.judas');
    }

    fixedUpdate(dt) {
        const origin = {x:60, y:30, z:0};
        const direction = {x:0, y:0, z:-2};
        const target = world.entity('4602');
        const ray = physics.raycast(origin,direction,20,{ignored:[this.owner]});
        const sweep = physics.sphereCast(origin,.5,direction,20,{ignored:[this.owner],includeLayers:['Default']});
        const sensor = physics.raycast(origin,direction,20,{ignored:[this.owner],includeSensors:true});
        const miss = physics.raycast(origin,direction,20,{ignored:[this.owner,target]});
        const excluded = physics.raycast(origin,direction,20,{excludeLayers:['Default']});
        const tagged = physics.raycast(origin,direction,20,{requiredTags:['danger'],includeSensors:true});
        const masked = physics.raycast(origin,direction,20,{includeLayers:[]});
        const overlap = physics.sphereCast(target.transform.position,.25,direction,1);
        const gravity = physics.gravity(target.transform.position);
        const t = this.state.tick;
        this.state.tick += 1;
        this.owner.velocity = {
            x:t===0 ? ray.distance : t===1 ? ray.point.z : t===2 ? Number(ray.entity.id)-4600 :
                t===3 ? (!miss ? 1 : 0) : t===4 ? gravity.x : t===5 ? (overlap && overlap.initialOverlap ? 1 : 0) : 0,
            y:t===0 ? ray.fraction : t===1 ? ray.normal.z : t===2 ? Number(sensor.entity.id)-4600 :
                t===3 ? (!excluded ? 1 : 0) : t===4 ? gravity.y : t===5 ? (!masked ? 1 : 0) : 0,
            z:t===0 ? sweep.distance : t===1 ? sweep.normal.z : t===2 ? Number(tagged.entity.id)-4600 :
                t===3 ? (ray && !ray.initialOverlap ? 1 : 0) : t===4 ? gravity.z : 0
        };
    }
}
