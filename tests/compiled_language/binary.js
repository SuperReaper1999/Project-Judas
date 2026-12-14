export function views() {
    const buffer = new ArrayBuffer(24);
    const bytes = new Uint8Array(buffer);
    const frame = new DataView(buffer,1,21);
    frame.setInt8(0,-7);
    frame.setUint16(1,0xfe12);
    frame.setInt32(3,-200000001, true);
    frame.setFloat32(7,12.5);
    frame.setFloat64(11,-234.125, true);
    const copy=buffer.slice(1,-3);
    const before = [frame.getInt8(0),frame.getUint8(0),frame.getUint16(1),frame.getUint16(1,true),
        frame.getInt32(3,true),frame.getUint32(3),frame.getFloat32(7),frame.getFloat64(11,true)];
    frame.setBigUint64(0,0xffeeddccbbaa9988n);
    const mixed=[String(frame.getBigInt64(0)),String(frame.getBigUint64(0,true))];
    frame.setBigInt64(8,-1n,true);
    bytes[0]=200;
    return [before,mixed,[...bytes],[...new Uint8Array(copy)],frame.byteOffset,frame.byteLength,
        frame.buffer===buffer,ArrayBuffer.isView(frame),ArrayBuffer.isView(copy),frame instanceof DataView];
}

export function bounds() {
    const b=new ArrayBuffer(9);
    const d=new DataView(b,1,4);
    const errors=[];
    for (const fn of [()=>new DataView({}),()=>new DataView(b,10),()=>new DataView(b,7,3),
        ()=>d.getInt8(-1),()=>d.getFloat32(1),()=>d.setUint16(3,15),()=>d.setBigInt64(0,3n),
        ()=>new Uint16Array(b),()=>new Int32Array(b,1,2),()=>new Float64Array(-1),
        ()=>new Uint8Array(2).set([1,2,3])]) {
        try { fn(); } catch (e) { errors.push(e.name); }
    }
    return [errors, [...new Uint8Array(b)], new DataView(b,9).byteLength];
}

export function typedMethods() {
    const a=Uint16Array.of(7,10,2,98,5);
    a.copyWithin(0,2,5);
    const b=a.toSorted();
    const c=a.toSorted((x,y)=>y-x);
    a.set(a.subarray(1),0);
    const d=a.map((v,i,source)=>{if(i===0) source[1]=97; return v+1;});
    const e=new Float32Array([NaN,-0,-32,0,1,10,4]).sort();
    const f=new BigInt64Array([10n,3n,-1n,32n]).sort();
    const g=new Uint8ClampedArray({0:2.5,1:3.5,3:300,length:4});
    g.set({0:12,1:13,length:2},1);
    return [[...a],[...b],[...c],[...d],a.buffer===d.buffer,b instanceof Uint16Array,
        Array.from(e,n=>Object.is(n,-0)?'-0':String(n)),Array.from(f,String),[...g],
        a.findLastIndex(x=>x>10),[...a.with(-2,63)],a.reduceRight((p,q)=>p-q)];
}

export function typedFromArrayLikeOrder() {
    const trace=[];
    const source={
        [Symbol.iterator]:null,
        get length(){trace.push('length');return 2;},
        get 0(){trace.push('read:0');return 4;},
        1:5
    };
    let output;
    function Result(n) {
        trace.push('construct:'+n);
        source[1]=8;
        output=new Uint8Array(n);
        return output;
    }
    const receiver={bonus:3};
    const result=Uint8Array.from.call(Result,source,function(value,index) {
        trace.push('map:'+index+':'+value+':'+output?.[0]+':'+(this===receiver));
        return {valueOf(){trace.push('convert:'+index);return value+receiver.bonus;}};
    },receiver);
    return [trace,[...result],result===output];
}

export function typedFromIterableOrder() {
    const trace=[];
    let acquisitions=0;
    const source={
        get [Symbol.iterator]() {
            trace.push('iterator:'+ ++acquisitions);
            return function() {
                let index=0;
                return {
                    next(){trace.push('next:'+index);return index<2?{value:++index,done:false}:{done:true};},
                    return(){trace.push('unexpected close');return {done:true};}
                };
            };
        }
    };
    function Result(n) {trace.push('construct:'+n);return new Uint8Array(n);}
    const result=Uint8Array.from.call(Result,source,(value,index)=>{
        trace.push('map:'+index);
        return {valueOf(){trace.push('convert:'+index);return value*10;}};
    });
    return [trace,[...result]];
}

export function typedFromAbruptOrder() {
    const trace=[];
    const badInput={
        get length(){trace.push('length');return 1;},
        get 0(){trace.push('unexpected read');return 1;}
    };
    function TooShort(){trace.push('short');return new Uint8Array(0);}
    function Result(n){trace.push('unexpected construct');return new Uint8Array(n);}
    function mapper(value){trace.push('unexpected map');return value;}
    const iterable={
        get [Symbol.iterator]() {
            trace.push('iterator');
            return ()=>({
                get next(){trace.push('get next');throw 'next getter failed';},
                return(){trace.push('close');throw 'close failed';}
            });
        }
    };
    const badStep={
        [Symbol.iterator]() {
            return {
                next(){trace.push('next');throw 'next call failed';},
                return(){trace.push('close step');return {done:true};}
            };
        }
    };
    for (const run of [()=>Uint8Array.from.call(TooShort,badInput,mapper),
        ()=>Uint8Array.from.call(Result,iterable,null),
        ()=>Uint8Array.from.call(Result,iterable,mapper),
        ()=>Uint8Array.from.call(Result,badStep,mapper)]) {
        try {run();} catch (e) {trace.push(e.name||e);}
    }
    return trace;
}

export function typedSourceOrder() {
    const trace=[];
    const values={
        get length(){ trace.push('length');return 2; },
        get 0(){ trace.push('read');return {valueOf(){trace.push('convert');values[1]++;return 4;}}; },
        1:7,
        [Symbol.iterator]:null
    };
    const made=new Uint8Array(values);
    const target=new Uint8Array(4);
    target.set(values,1);
    try{target.set(values,3);}catch(e){trace.push(e.name);}
    const iterable={
        get [Symbol.iterator](){
            trace.push('iterator');
            return function*(){yield 3;yield 5;};
        }
    };
    const result=new Uint8Array(iterable);
    const bad={
        [Symbol.iterator](){return {
            next(){throw 'step';},
            return(){trace.push('close');return {};}
        };}
    };
    for(const op of [()=>new Uint8Array(bad),()=>Uint8Array.from(bad)]){
        try{op();}catch(e){trace.push(e);}
    }
    return [trace,[...made],[...target],[...result]];
}

export function typedCopyAndApply() {
    const trace=[];
    const input=new Uint8Array([1,2,3]);
    Object.defineProperties(input,{
        length:{get(){trace.push('length');return 1;}},
        [Symbol.iterator]:{get(){trace.push('iterator');return function*(){yield 9;};}}
    });
    const dest=new Uint8Array(5);
    dest.set(input,1);
    dest.set(dest.subarray(0,4),1);
    const args=(...xs)=>xs;
    const copy=new Uint8Array(input);
    input[0]=4;
    return [[...dest],[...copy],args.apply(null,input),Reflect.apply(args,null,input),
        [...Uint8Array.from(input)],trace];
}

export function typedLiveBounds() {
    const log=[],b=new ArrayBuffer(3,{maxByteLength:6}),a=new Uint8Array(b);
    a.set([9,8,7]);
    const result=a.with(-3,{valueOf(){b.resize(2);a[1]=77;return 31;}});
    a.set({get length(){log.push('length');return 3;},get 0(){log.push('read');return 66;},1:5,2:6},
          {valueOf(){b.resize(5);return 1;}});
    try{a.with(1,{valueOf(){b.resize(1);return 2;}});}catch(e){log.push(e.name);}
    try{a.fill(3n,{valueOf(){log.push('unexpected start');return 0;}});}catch(e){log.push(e.name);}
    const before=[...a];
    try{a.copyWithin({valueOf(){b.transfer();return 0;}},0,1);}catch(e){log.push(e.name);}
    return [log,before,[...result]];
}

export function borrowedIterators() {
    const map=new Map([[10,42],[11,43],[12,44]]);
    map.length=2;
    map[0]=6;
    map[1]=8;
    const generic=Array.prototype.values.call(map);
    const first=generic.next().value;
    map.delete(10);
    const values=Uint8Array.prototype.values;
    const trace=[];
    try{values.call([1,2]);}catch(e){trace.push(e.name);}
    const view=new Uint8Array([2,3]);
    view.buffer.transfer();
    try{
        const cursor=Array.prototype.keys.call(view);
        trace.push('created');
        cursor.next();
    }catch(e){trace.push(e.name);}
    return [first,[...generic],[...map.values()],trace,values===Array.prototype.values,
        [...Array.prototype.values.call('A🌙')].map(x=>x.charCodeAt(0)),
        [...Array.prototype.keys.call(7)]];
}

export function typedRawCopies() {
    const b=new ArrayBuffer(12);
    const words=new Uint32Array(b),values=new Float32Array(b);
    words.set([0x7fc01234,0x80000000,0xffc05678]);
    const copied=new Float32Array(values);
    const changed=values.with(1,19);
    const reverse=values.toReversed();
    const dest=new Float32Array(3);
    dest.set(values.subarray(1,3),1);
    values.copyWithin(1,0,2);
    return [copied,changed,reverse,dest,values].map(v=>[...new Uint32Array(v.buffer)]);
}

export function typedSortViews() {
    const b=new ArrayBuffer(3,{maxByteLength:6}),v=new Uint8Array(b);
    v.set([7,5,6]);
    const sorted=v.toSorted((x,y)=>{v[0]=0;return x-y;});
    v.sort((x,y)=>{b.resize(1);return x-y;});
    const a=new Int16Array([9,1,4,10,5,2,8,3]);
    const normal=a.toSorted((x,y)=>y-x);
    const invalid=[];
    try{a.sort(()=>{a.buffer.transfer();return 0;});}catch(e){invalid.push(e.name);}
    return [[...sorted],[...v],[...normal],invalid,a.length];
}

export function typedSliceEffects() {
    const view=new Uint8Array([3,4,5,6]);
    view.constructor={[Symbol.species]:function(n){return new Uint8Array(view.buffer,1,n);}};
    const result=view.slice(0,3);
    const empty=new Uint16Array(4);
    const zero=empty.slice(2,{valueOf(){empty.buffer.transfer();return 0;}});
    const source=new Uint8Array([22,17]);
    const log=[];
    source.constructor={[Symbol.species]:function(n){log.push(n);return new BigInt64Array(n);}};
    const converted=source.map(value=>{log.push(value);return BigInt(value);});
    return [[...result],[...view],zero.length,empty.buffer.detached,log,Array.from(converted,String)];
}

export function typedArgumentBounds() {
    const trace=[];
    const b=new ArrayBuffer(4,{maxByteLength:8}),a=new Uint8Array(b,1,2);
    const length={valueOf(){trace.push('length');return 0;}};
    try{new Uint16Array(b,8,length);}catch(e){trace.push(e.name);}
    b.resize(0);
    a.constructor={[Symbol.species]:function(buffer,off,n){
        trace.push([buffer===b,off,n]);return new Uint8Array(2);
    }};
    return [a.subarray(0).length,trace];
}
