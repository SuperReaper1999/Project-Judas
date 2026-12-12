import {signals} from 'judas';

// Only a new hard contact counts. Resting weight and tangential scrapes cannot
// trigger a chain. Queue the result for the next fixed step, after all contacts.
export default class {
    onCollisionEnter({normalImpulse,relativeVelocity:v,normal:n,point}){
        if(normalImpulse==null||normalImpulse<180)return;
        const closing=-(v.x*n.x+v.y*n.y+v.z*n.z);
        if(closing<4)return;
        signals.emit('yard.contact',{v,point,closing,normalImpulse});
    }
}
