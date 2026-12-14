import Original, {properties} from './subject.js';
import {world,physics,console,saves} from 'judas';
export {properties};
const v = (x=0,y=0,z=0) => ({x,y,z});
const box = '248ca2c01ae1684d44885237c41f24d2';

export default class extends Original {
    fixedUpdate(dt) {
        super.fixedUpdate(dt);
        const tick = this.tick = (this.tick || 0) + 1;
        if (tick === 1) {
            this.body = world.spawnPrefab(box,{position:v(0,8,0),rotation:{x:0,y:0,z:0,w:1}});
            return;
        }
        const b = this.body;
        if (tick === 2) {
            const errors = [];
            for (const op of [()=>b.applyImpulse(v(NaN)),()=>b.setMotionType('wrong'),
                ()=>physics.closestPoint(v(),-1),()=>physics.makeDynamic([b.id,'0'])]) {
                try { op(); errors.push('accepted'); } catch(e) { errors.push(e.name); }
            }
            const tags = [b.hasTag('arcade_drive'),b.addTag('arcade_drive'),b.hasTag('arcade_drive'),
                b.removeTag('arcade_drive'),b.hasTag('arcade_drive')];
            const gravity = [b.gravity.select(world.entity('2')),b.gravity.state.sourceId,
                b.gravity.setUniform(v(0,-4)),b.gravity.acceleration.y,b.gravity.clear()];
            const state = [b.parent===null,b.collider!=null,b.classification.collisionLayer,
                b.setCollisionFilter({mask:null}),b.setColliderEnabled(false),b.setColliderEnabled(true),
                saves.exclude(b),saves.exclude(b,false)];
            const at = b.centerOfMass;
            const overlap = physics.overlapShape({kind:'sphere',radius:1},{position:at},8);
            const nearest = physics.closestPoint(v(at.x,at.y+1,at.z),2);
            const box = world.overlap(v(at.x-.1,at.y-.1,at.z-.1),v(at.x+.1,at.y+.1,at.z+.1));
            const query = [overlap.hits.map(h=>h.entityId),nearest?.entity?.id,box.map(e=>e.id)];
            const inertia = b.inertiaWorld;
            b.angularVelocity = v(0,.1);
            b.applyImpulse(v(b.mass,0,0));
            b.applyForceAtPoint(v(0,b.mass*3,0),at);
            b.applyTorque(v(0,.1,0));
            console.log('SERVICE '+JSON.stringify({errors,tags,gravity,state,query,
                mass:b.mass,inertia:inertia.y.y,id:b.id,sleeping:b.sleeping}));
        } else if (tick === 4) {
            const speed = b.velocity.x, spin = b.angularVelocity.y;
            const motion = [b.setMotionType('kinematic'),b.motionType];
            const target = {position:v(0,9,0),rotation:{x:0,y:0,z:0,w:1}};
            motion.push(b.moveKinematic(target),b.kinematicMotion.control);
            console.log('SERVICE '+JSON.stringify({speed,spin,motion}));
        } else if (tick === 6) {
            const next = [b.transform.position.y,b.stopKinematic(),physics.makeDynamic([b.id]),b.motionType];
            const joint = physics.createJoint(world.entity('10'),{type:'ball',bodyA:b,anchorB:b.centerOfMass});
            const link = [joint.valid,joint.configure({anchorB:v(0,9,0)}),joint.destroy(),joint.valid];
            try { joint.configure({anchorB:v()}); } catch(e) { link.push(e.name); }
            console.log('SERVICE '+JSON.stringify({next,link}));
        } else if (tick === 12) {
            b.destroy();
        } else if (tick === 13) {
            console.log('SERVICE '+JSON.stringify({removed:!b.valid}));
            // An isolated box in zero gravity can settle without depending on
            // how long the workshop's articulated shelves take to come to rest.
            this.resting = world.spawnPrefab(box,{position:v(50,8,0),rotation:{x:0,y:0,z:0,w:1}});
        } else if (tick === 14) {
            const idle = this.resting;
            idle.gravity.setUniform(v());
            idle.velocity = v();
            idle.angularVelocity = v();
        } else if (tick === 120) {
            const idle = this.resting;
            const asleep = idle.sleeping;
            const hit = physics.closestPoint(idle.centerOfMass,1);
            idle.applyImpulse(v(idle.mass,0,0));
            console.log('SERVICE '+JSON.stringify({asleep,found:hit?.entity?.id===idle.id}));
        } else if (tick === 121) {
            const idle = this.resting;
            console.log('SERVICE '+JSON.stringify({awake:!idle.sleeping,speed:idle.velocity.x}));
            idle.destroy();
        }
    }
}
