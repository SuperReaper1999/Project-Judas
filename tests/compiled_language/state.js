import { session } from 'judas';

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
        circular, {x:Infinity}
    ];
    const events=[];
    for (const item of input) {
        session.set(key,data);
        try { session.set(key,item); events.push('accepted'); }
        catch (e) { events.push(e.name); }
        events.push(session.get(key).value ?? null);
    }
    session.delete(key);
    for (let i=0;i<events.length;i+=2) {
        if (events[i] !== 'TypeError' || events[i+1] !== 5)
            throw new Error('invalid session write '+(i/2)+' changed valid state or succeeded');
    }
    if (getterCalls !== 0) throw new Error('validation called an accessor');
    return [events,getterCalls];
}
