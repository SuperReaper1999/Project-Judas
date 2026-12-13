import { session, world } from 'judas';

export function plainState() {
    const key = 'compiler.state';
    const hidden = Symbol('metadata');
    let getterCalls = 0;
    const circular = {};
    circular.self = circular;
    const data = {value:5};
    const input = [
        {value:6,[hidden]:7},
        {nested:{[hidden]:'extra'}},
        {id:hidden},
        {id:7n},
        {get value() {getterCalls++; return 6;}},
        circular, {x:Infinity},
        {number:JSON.rawJSON('12345678901234567890123')},
        Object.setPrototypeOf(new Date(0),null)
    ];
    const events=[];
    for (const item of input) {
        session.set(key,data);
        try { session.set(key,item); events.push('accepted'); }
        catch (e) { events.push(e.name); }
        events.push(session.get(key).value ?? null);
    }
    const plain=Object.assign(Object.create(null),{rawJSON:'plain'});
    session.set(key,plain);
    if (session.get(key).rawJSON!=='plain') throw Error('ordinary record changed');
    session.delete(key);
    for (let i=0;i<events.length;i+=2) {
        if (events[i] !== 'TypeError' || events[i+1] !== 5)
            throw new Error('invalid session write '+(i/2)+' changed valid state or succeeded');
    }
    if (getterCalls !== 0) throw new Error('validation called an accessor');
    return [events,getterCalls];
}

export function protectedDestinations() {
    // A zero ID is a valid skipped row. Keep the shape valid so an
    // unrelated length or missing-entity error cannot hide this regression.
    const ids=BigUint64Array.of(0n);
    const b=new ArrayBuffer(48,{maxByteLength:96});
    const rows=new Float64Array(b,0,6).fill(11);
    const frozen=new Float64Array(b.sliceToImmutable());
    const log=[];
    function read(dst) {
        try {log.push(world.readCharacterMotion(ids,dst));}
        catch (e) {log.push(e.name);}
    }
    read(rows);
    read(frozen);
    b.resize(16);
    read(rows);
    b.resize(48);
    read(rows);
    b.transfer();
    read(rows);
    if (log.join()!=='true,TypeError,TypeError,true,TypeError'||frozen.some(x=>x!==11))
        throw Error('invalid motion destination '+log);
    return [log,[...frozen]];
}
