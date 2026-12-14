import Original, {properties} from './subject.js';
import {world,console,input} from 'judas';
export {properties};

export default class extends Original {
    fixedUpdate(dt) {
        super.fixedUpdate(dt);
        const tick = this.tick = (this.tick || 0) + 1;
        const motor = this.entity.character;
        if (tick === 2) {
            const seen = [];
            const check = fn => {
                try { seen.push(fn()); } catch (e) { seen.push(e.name); }
            };
            const id = BigInt(this.entity.id);
            const ids = new BigUint64Array([9n,id,0n,id,10n]).subarray(1,4);
            const data = new Float64Array(20).fill(37);
            const rows = data.subarray(1,19);
            const empty = new Float64Array(12).fill(73);
            check(()=>world.readCharacterMotion(new BigUint64Array([id,999999n]),empty));
            check(()=>world.readCharacterMotion(ids,new Float64Array(17)));
            check(()=>world.readCharacterMotion(ids,new Float32Array(18)));
            const shared = new ArrayBuffer(64);
            check(()=>world.readCharacterMotion(new BigUint64Array(shared,0,1),new Float64Array(shared,8,6)));
            const detached = new Float64Array(18);
            detached.buffer.transfer();
            check(()=>world.readCharacterMotion(ids,detached));
            check(()=>motor.configure({radius:-1}));
            check(()=>motor.configure({gravityScale:1}));
            motor.enabled = true;
            const read = world.readCharacterMotion(ids,rows);
            const p = this.entity.transform.position, v = motor.velocity;
            const input = [p.x,p.y,p.z,v.x,v.y,v.z];
            const readback = input.every((n,i)=>n===rows[i] && n===rows[i+12]);
            rows[3]=1; rows[15]=NaN;
            check(()=>world.setCharacterVelocities(ids,rows));
            const unchanged = motor.velocity.x === v.x;
            rows[15] = 3;
            const write = world.setCharacterVelocities(ids,rows);
            console.log('SERVICE '+JSON.stringify({seen,read,readback,write,unchanged,
                padding:data[0]===37 && data[19]===37 && rows.slice(6,12).every(n=>n===37),
                untouched:empty.every(n=>n===73),velocity:motor.velocity.x}));
        } else if (tick === 4) {
            const errors = [], a = world.entity('8'), b = world.entity('9');
            const ids = [a.id,b.id];
            const poses = new Float64Array([9,-1,6,0,1,0,0,0, 1,6,0,1,0,0,0,9]).subarray(1,15);
            const old = a.transform.position.y;
            poses[10] = 0;
            try { world.setPoses(ids,poses); } catch(e) { errors.push(e.name); }
            const atomic = a.transform.position.y === old;
            poses[10] = 1;
            const order = [];
            Object.defineProperty(ids,0,{get(){order.push('get');poses[1]=7;return '8';}});
            const detached = new Float64Array(7);
            const trigger = [];
            Object.defineProperty(trigger,0,{get(){order.push('detach');detached.buffer.transfer();return '9';}});
            try { world.setPoses(trigger,detached); } catch(e) { errors.push(e.name); }
            const ok = world.setPoses(ids,poses);
            console.log('SERVICE '+JSON.stringify({order,errors,atomic,ok,y:[a.transform.position.y,b.transform.position.y]}));
            input.setTiltEnabled(true);
        } else if (tick === 11) {
            const [first,other] = input.touches;
            this.held = first.id;
            first.x = 0;
            const rumble = [input.rumble({device:'phone',low:.5,high:.25,seconds:.1}),
                input.rumble({device:'gamepad',gamepad:'test-pad',low:.125,high:.75,seconds:.05})];
            console.log('SERVICE '+JSON.stringify({tilt:input.tilt,distinct:this.held!==other.id,
                first:input.touches[0].x,other:other.x,rumble}));
        } else if (tick === 19) {
            const contacts = input.touches, finger = contacts[0];
            input.stopRumble();
            console.log('SERVICE '+JSON.stringify({held:finger.id===this.held,contacts:contacts.length,
                x:finger.x,y:finger.y,pressure:finger.pressure,tilt:input.tilt}));
        } else if (tick === 25) {
            input.setTiltEnabled(false);
            console.log('SERVICE '+JSON.stringify({contacts:input.touches.length,phone:input.canRumble.phone}));
        }
    }
}
