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
