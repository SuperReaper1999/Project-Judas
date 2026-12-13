const caught=fn=>{
    try {return fn();}
    catch (e) {return e.name;}
};

export function sharedGrowth() {
    const b=new SharedArrayBuffer(10,{maxByteLength:10});
    const track=new Uint16Array(b,2),fixed=new Uint16Array(b,2,2);
    const view=new DataView(b,2);
    track.set([0x1234,0x5678]);
    const first=[b.byteLength,b.maxByteLength,b.growable,track.length,view.byteLength,track.buffer===b];
    b.grow(10);
    const slice=b.slice(2,8);
    track[0]=0x2222;
    const copied=new Uint16Array(slice);
    return [first,b.byteLength,track.length,fixed.length,view.byteLength,view.getUint16(0,true),
        [...copied],slice.growable,slice instanceof SharedArrayBuffer,b instanceof ArrayBuffer,
        Object.prototype.toString.call(b),SharedArrayBuffer[Symbol.species]===SharedArrayBuffer,
        [()=>new SharedArrayBuffer(6,{maxByteLength:14}),()=>b.grow(3),()=>b.grow(15),()=>new SharedArrayBuffer(-1),()=>SharedArrayBuffer(1),
         ()=>new SharedArrayBuffer(1).grow(1),()=>ArrayBuffer.prototype.slice.call(b),
         ()=>SharedArrayBuffer.prototype.slice.call(new ArrayBuffer(1))].map(caught)];
}

export function sharedSpecies() {
    const events=[];
    class Slice extends SharedArrayBuffer {
        constructor(n) { super(n);events.push(n); }
    }
    class Buffer extends SharedArrayBuffer {
        static get [Symbol.species]() { events.push('species');return Slice; }
    }
    const a=new Buffer(6);
    const view=new Uint8Array(a);
    view.set([1,2,3]);
    const s=a.slice(1,4);
    const wrong=new SharedArrayBuffer(2);
    wrong.constructor={[Symbol.species]:ArrayBuffer};
    const reverse=new ArrayBuffer(2);
    reverse.constructor={[Symbol.species]:SharedArrayBuffer};
    return [s instanceof Slice,events,[...new Uint8Array(s)],
        caught(()=>wrong.slice()),caught(()=>reverse.slice())];
}

export function integerOperations() {
    const results=[];
    for (const ctor of [Int8Array,Uint8Array,Int16Array,Uint16Array,Int32Array,Uint32Array]) {
        const a=new ctor(new SharedArrayBuffer(16),4);
        const b=new ctor(a.buffer);
        const ops=[Atomics.store(a,0,255.98),Atomics.add(a,0,3),Atomics.sub(a,0,4),
            Atomics.and(a,0,127),Atomics.or(a,0,4),Atomics.xor(a,0,15),Atomics.exchange(a,0,1025),
            Atomics.compareExchange(a,0,500,3),Atomics.compareExchange(a,0,1025,-5),
            Atomics.load(a,0),b[4/ctor.BYTES_PER_ELEMENT]];
        results.push(ops);
    }
    const normal=new Uint8Array(2);
    return [results,Atomics.store(normal,1,-1),Atomics.add(normal,1,2),normal[1],
        [0,1,2,3,4,8,16].map(x=>Atomics.isLockFree(x)),Object.prototype.toString.call(Atomics)];
}

export function bigIntegerOperations() {
    const results=[];
    for (const ctor of [BigInt64Array,BigUint64Array]) {
        const a=new ctor(new SharedArrayBuffer(16));
        results.push([Atomics.store(a,1,"18446744073709551615"),Atomics.add(a,1,2n),
            Atomics.or(a,1,8n),Atomics.compareExchange(a,1,9n,-1n),Atomics.exchange(a,1,"2"),
            Atomics.and(a,1,true),Atomics.xor(a,1,-3n),Atomics.sub(a,1,-1n),a[1]].map(String));
    }
    return results;
}

export function atomicsEdges() {
    const a=new Int32Array(new SharedArrayBuffer(8));
    const b=new Int16Array(2);
    const f=new Int16Array(new ArrayBuffer(4,{maxByteLength:8}));
    const retired={valueOf(){f.buffer.resize(0);return 3;}};
    return [()=>Atomics.load(new Uint8ClampedArray(2),0),()=>Atomics.add(new Float32Array(1),0,1),
        ()=>Atomics.load(b,2),()=>Atomics.load(b,-1),()=>Atomics.exchange(a,0,2n),
        ()=>Atomics.add(new BigInt64Array(1),0,1),()=>Atomics.notify(a,0),
        ()=>Atomics.notify(b,0),()=>Atomics.notify(new Int32Array(1),0),
        ()=>Atomics.wait(a,0,0,0),()=>Atomics.wait(a,0,1,0),
        ()=>Atomics.pause(),()=>Atomics.pause(-1),()=>Atomics.pause(1.25),()=>Atomics.pause("2"),
        ()=>Atomics.store(f,1,retired)].map(caught);
}
