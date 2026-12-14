import Contact from './subject.js';
import {signals,console} from 'judas';

export default class extends Contact {
    constructor({entity}) {
        super();
        this.owner = entity;
        this.tick = 0;
        this.received = [];
    }
    start() {
        if (this.owner.id === '4005') signals.subscribe('capture');
    }
    onSignal({payload,sequence}) {
        this.received.push([this.tick,sequence,
            typeof payload === 'string' || Array.isArray(payload) ? payload.length : payload]);
    }
    fixedUpdate() {
        if (this.owner.id !== '4005') return;
        if (++this.tick === 2) {
            const calls = [];
            const capture = x => {
                try { return signals.emit('capture',x).recipients; } catch(e) { return e.name; }
            };
            const cyclic = {};
            cyclic.child = cyclic;
            const getter = () => { calls.push('get'); return 8; };
            const indexed = Object.defineProperty([],0,{get:getter});
            const exotic = new Proxy({},{
                ownKeys(){ calls.push('keys'); return []; },
                getPrototypeOf(){ calls.push('proto'); return null; }
            });
            const invalid = [
                {get x(){return getter();}}, {set x(v){calls.push('set');}}, indexed, exotic,
                {toJSON:getter}, {[Symbol('k')]:2}, {x:undefined}, [1,,3], Object.assign([1],{meta:true}),
                Object.create({a:1}), new Date(0), new Number(7), new Uint8Array([1]), cyclic, this.owner,
                NaN, Infinity, 1n, Array(1024).fill(1), 'x'.repeat(16383),
                [[[[[[[[[1]]]]]]]]]
            ].map(capture);
            const plain = Object.create(null);
            plain.n = 7;
            Object.defineProperty(plain,'hidden',{value:12});
            const valid = [
                null,false,'🐧',Object.freeze([1,2,3]),{a:plain,b:plain},
                Object.defineProperty([],0,{value:4}),Array(1023).fill(1),'x'.repeat(16382),
                {recovered:true}
            ].map(capture);
            plain.n = 8;
            console.log('SERVICE '+JSON.stringify({calls,invalid,valid,pending:this.received.length}));
        } else if (this.tick === 4) {
            console.log('SERVICE '+JSON.stringify({received:this.received}));
        }
    }
}
