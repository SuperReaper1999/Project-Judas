export function growingViews() {
    const b=new ArrayBuffer(8,{maxByteLength:16});
    const a=new Uint16Array(b,2),fixed=new Uint16Array(b,2,3);
    const tail=a.subarray(1),part=a.subarray(1,3);
    const v=new DataView(b,2),w=new DataView(b,2,3);
    const log=[];
    function details(x) {
        try {return [x.length,x.byteLength,x.byteOffset,x.buffer===b,x[0]];}
        catch (e) {return e.name;}
    }
    function record() {
        log.push([b.byteLength,b.maxByteLength,b.resizable,b.detached,b.immutable,
            ...[a,fixed,tail,part,v,w].map(details)]);
    }
    a.set([5,9,13]);
    record();
    for(const n of [7,4,2,1,6,11,16]) {b.resize(n);record();}
    return [log,[...a],[...fixed],[...tail]];
}

export function movedViews() {
    const b=new ArrayBuffer(4,{maxByteLength:8});
    const view=new Uint8Array(b);
    view.set([1,5,8,9]);
    const slice=b.slice(1);
    const v=new DataView(b);
    const next=b.transfer(6);
    const before=[b.detached,b.resizable,b.byteLength,b.maxByteLength,
        next.resizable,next.maxByteLength,[...new Uint8Array(next)],
        [...new Uint8Array(slice)],view.length,view.byteOffset,view.buffer===b,v.buffer===b];
    const fixed=next.transferToFixedLength(3);
    const errors=[];
    for (const fn of [()=>v.byteLength,()=>v.byteOffset,()=>v.getInt8(0),
        ()=>new DataView(b),()=>new Uint8Array(b),()=>view.map(x=>x),()=>[...view],
        ()=>b.transfer(),()=>b.resize(2),()=>b.slice(),()=>fixed.resize(2),
        ()=>new ArrayBuffer(5,{maxByteLength:4})]) {
        try {fn();errors.push('ok');} catch(e) {errors.push(e.name);}
    }
    return [before,errors,fixed.resizable,fixed.maxByteLength,fixed.immutable,
        next.detached,[...new Uint8Array(fixed)]];
}

export function immutableBuffers() {
    const b=Uint8Array.of(1,2,3,4).buffer;
    const copy=b.sliceToImmutable(1,3);
    const a=new Uint8Array(copy);
    const fixed=b.transferToImmutable(6);
    const errors=[];
    for(const fn of [()=>Reflect.set(a,0,12),()=>a.fill(1),()=>a.reverse(),()=>a.set([]),()=>a.sort(),
        ()=>a.copyWithin(0,1),()=>{a[0]=0;},()=>new DataView(copy).setUint8(0,1),
        ()=>copy.slice(),()=>copy.sliceToImmutable(),()=>copy.transfer(),()=>copy.transferToImmutable(),()=>copy.resize(1)]) {
        try {fn();errors.push('ok');} catch(e) {errors.push(e.name);}
    }
    return [copy.immutable,copy.resizable,b.detached,fixed.immutable,
        [...a],[...new Uint8Array(fixed)],errors,
        Object.getOwnPropertyDescriptor(a,'0')];
}

export function viewCoercion() {
    const log=[];
    function attempt(run) {
        try {log.push(run());} catch (e) {log.push(e.name);}
    }
    const b=new ArrayBuffer(8,{maxByteLength:12});
    const v=new DataView(b);
    const growing=new Uint8Array(b,2);
    growing.fill(3);
    const fixed=new Uint16Array(b,2,2);
    attempt(()=>v.setUint32(3,{valueOf(){log.push('value');b.resize(4);return 5;}}));
    attempt(()=>v.getUint32({valueOf(){log.push('index');b.resize(2);return 0;}}));
    attempt(()=>fixed.at(0));
    b.resize(11);
    const tail=new Uint16Array(b,2);
    log.push([tail.length,tail.byteLength]);
    attempt(()=>growing.set({length:1,get 0(){b.resize(1);return 5;}}));
    b.resize(8);
    const iter=growing.values();
    log.push(iter.next().value);
    const next=b.transfer();
    attempt(()=>iter.next());
    attempt(()=>v.setInt8(0,{valueOf(){log.push('late');return 6;}}));
    return [log,[...new Uint8Array(next)]];
}

export function viewPrototypes() {
    const proto=Object.getPrototypeOf(Uint8Array.prototype);
    const base=Object.getPrototypeOf(Uint8Array);
    class Samples extends Uint8Array {}
    const a=Samples.of(9,10,11);
    const data=new DataView(a.buffer);
    const log=[];
    for (const [where,key] of [[proto,'length'],[proto,'byteLength'],[proto,'buffer'],
        [DataView.prototype,'byteOffset'],[ArrayBuffer.prototype,'byteLength']]) {
        const get=Object.getOwnPropertyDescriptor(where,key).get;
        const receiver=where===proto?a:where===DataView.prototype?data:a.buffer;
        const value=get.call(receiver);
        log.push([get.name,key==='buffer'?value===a.buffer:value]);
        try {get.call({});} catch(e) {log.push(e.name);}
    }
    for (const ctor of [Uint8Array,DataView,ArrayBuffer,base]) {
        try {ctor(2);} catch(e) {log.push(e.name);}
    }
    const copied=Uint8Array.from.call(Int32Array,a,n=>n+256);
    return [log,a.constructor.name,base.name,proto.constructor===base,
        base===Object.getPrototypeOf(Int32Array),a instanceof Samples,a instanceof Uint8Array,
        copied instanceof Int32Array,[...copied],Uint8Array.from===Float64Array.from,
        proto[Symbol.toStringTag],Samples[Symbol.species]===Samples,
        Object.prototype.toString.call(a),a.values===a[Symbol.iterator]];
}

export function viewSpecies() {
    const log=[];
    class Large extends Uint16Array {
        constructor(...args) {super(...args); log.push('alloc '+this.length);}
    }
    class Samples extends Uint8Array {
        static get [Symbol.species]() {log.push('species');return Large;}
    }
    const bytes=new Samples([1,3,5]);
    const mapped=bytes.map(function(v,i) {
        log.push('run '+i);
        return { valueOf() {log.push('value '+i);return v+256;} };
    });
    const keep=bytes.filter((x,i)=>{log.push('keep '+i);return x>2;});
    const slice=bytes.slice(1);
    const reversed=bytes.toReversed();
    const clipped=bytes.with(0,300);
    const results=[mapped,keep,slice,reversed,clipped].map(v=>[v.constructor.name,[...v]]);
    class Child extends Uint16Array {}
    const a=new Child([5,8,6]);
    const tail=a.subarray(1);
    tail[0]=11;
    let error;
    class Broken extends Uint8Array {
        static get [Symbol.species]() {return Array;}
    }
    try {new Broken([1]).slice();} catch (e) {error=e.name;}
    return [results,log,tail instanceof Child,[...a],error];
}

export function shrinkingAssignment() {
    const b=new ArrayBuffer(3,{maxByteLength:7});
    const view=new Uint8Array(b);
    const log=[];
    view[1]={valueOf(){log.push('set');b.resize(1);return 34;}};
    b.resize(3);
    Object.defineProperty(view,'1',{value:{valueOf(){log.push('def');return 41;}}});
    const kept=[...view];
    const frozen=new Uint8Array(b.sliceToImmutable());
    const result=Reflect.set(frozen,1,2);
    return [log,kept,result,[...frozen]];
}

export function typedNumericPropertyNames() {
    const view=new Uint8Array([31]);
    const child=Object.create(view);
    const proto=Object.create(Uint8Array.prototype);
    Object.setPrototypeOf(view,proto);
    const log=[];
    const keys=['0','1','-0','-1','1.25','Infinity','-Infinity','1e-7',
        '1e+21','4294967295','0.000001','1000000000000000100','NaN','01','1.0','+1','0x0',' 1'];
    function setBigInt(key) {
        try {return Reflect.set(view,key,1n);} catch (e) {return e.name;}
    }
    return keys.map(key=>{
        Object.defineProperty(proto,key,{value:'inherited',writable:true});
        const before=[view[key],key in view,child[key],key in child,Object.hasOwn(view,key)];
        const other={};
        const value={valueOf(){log.push(key);return 9;}};
        const alternate=Reflect.set(view,key,value,other);
        const inherited=Reflect.set(child,key,value);
        const conversion=setBigInt(key);
        const write=Reflect.set(view,key,value);
        const desc=Object.getOwnPropertyDescriptor(view,key);
        return [key,before,alternate,Object.hasOwn(other,key),inherited,Object.hasOwn(child,key),
            conversion,write,desc?.value===value?'object':desc?.value,
            Reflect.defineProperty(view,key,{value:27}),Reflect.deleteProperty(view,key),log.slice()];
    });
}

export function typedNumericPropertyConversionPaths() {
    const log=[];
    const buffer=new ArrayBuffer(1,{maxByteLength:4});
    const view=new Uint8Array(buffer);
    function grow(label) {
        return {valueOf(){log.push(label);buffer.resize(2);return 19;}};
    }
    Reflect.set(view,'1',grow('reflect'));
    const byReflect=view[1];
    buffer.resize(1);
    view['1']=grow('named');
    const byName=view[1];
    buffer.resize(1);
    view[1]=grow('numeric');
    const byNumber=view[1];
    const immutable=new Uint8Array(buffer.sliceToImmutable());
    const value={valueOf(){log.push('immutable');return 7;}};
    immutable['0']=value;
    const failed=Reflect.set(immutable,'0',value);
    const dropped=Reflect.set(immutable,'-0',value);
    const other=new Uint8Array(1);
    const target={};
    const notDefined=Reflect.set(target,'-1',value,other);
    return [byReflect,byName,byNumber,[...immutable],failed,dropped,notDefined,Object.hasOwn(other,'-1'),log];
}

export function bufferSpecies() {
    const log=[];
    class Large extends ArrayBuffer {
        constructor(n){super(n+1);log.push(n);}
    }
    class Binary extends ArrayBuffer {
        static get [Symbol.species]() {log.push('species');return Large;}
    }
    const b=new Binary(4);
    new Uint8Array(b).set([1,3,6,9]);
    const copied=b.slice(1,-1);
    const frozen=b.sliceToImmutable(1,-1);
    return [copied.constructor.name,[...new Uint8Array(copied)],
        frozen.constructor.name,[...new Uint8Array(frozen)],log];
}

export function typedConversionAfterResize() {
    const log=[];
    function record(label,run) {
        try {log.push([label,run()]);} catch (e) {log.push([label,e.name]);}
    }
    const data=new ArrayBuffer(4,{maxByteLength:8});
    const numbers=new Uint8Array(data);
    const numericResult=function(length) {return numbers;};
    record('from',()=>Uint8Array.from.call(numericResult,[7,9],(value,i)=>{
        if (!i) return value;
        data.resize(1);
        return 1n;
    }).length);
    log.push([...numbers]);
    data.resize(4);
    record('detached from',()=>Uint8Array.from.call(numericResult,[2],()=>{
        data.transfer();
        return Symbol('bad');
    }).length);

    const storage=new ArrayBuffer(16,{maxByteLength:32});
    const integers=new BigInt64Array(storage);
    record('bigint from',()=>BigInt64Array.from.call(function(length) {return integers;},[2n],()=>{
        storage.resize(0);
        return 2;
    }).length);
    record('bigint set',()=>Reflect.set(integers,3,2));
    record('bad bigint text',()=>Reflect.set(integers,3,'not a number'));

    const output=new ArrayBuffer(3,{maxByteLength:6});
    const mapped=new Uint8Array(output);
    class Input extends Uint8Array {
        static get [Symbol.species]() {return function(length) {return mapped;};}
    }
    record('map',()=>new Input([2,3]).map((value,i)=>{
        if (!i) return value;
        output.resize(1);
        return 1n;
    }).length);
    log.push([...mapped]);
    return log;
}

export function typedWritesAfterResize() {
    const data=new ArrayBuffer(4,{maxByteLength:8});
    const numbers=new Uint8Array(data);
    const log=[];
    try {
        numbers.set({length:2,0:7,get 1() {data.resize(1);return 1n;}});
    } catch (e) {log.push(e.name);}
    log.push(Reflect.set(numbers,2,{valueOf(){log.push('convert once');return 93;}}));
    try { numbers[2]=Symbol('bad'); } catch (e) {log.push(e.name);}
    data.resize(4);
    log.push([...numbers]);
    return log;
}

export function typedDefinitionErrors() {
    const log=[];
    function check(label,op) {
        try {log.push([label,op()]);} catch(e) {log.push([label,e.name]);}
    }
    const a=new Uint8Array([7]);
    const bad={valueOf(){log.push('convert');throw new RangeError('element');}};
    check('reflect',()=>Reflect.defineProperty(a,0,{value:bad}));
    check('object',()=>Object.defineProperty(a,0,{value:bad})===a);
    check('bigint',()=>Reflect.defineProperty(new BigInt64Array(1),0,{value:1}));
    check('receiver',()=>Reflect.set({},0,bad,a));
    check('descriptor',()=>Reflect.defineProperty(a,0,{get value(){throw new RangeError('getter');}}));
    check('trap',()=>Reflect.defineProperty(new Proxy(a,{
        defineProperty(){throw new RangeError('trap');}
    }),0,{value:bad}));
    check('forward',()=>Reflect.defineProperty(new Proxy(a,{}),0,{value:bad}));
    check('invalid',()=>Reflect.defineProperty(a,-1,{value:bad}));
    check('flags',()=>Reflect.defineProperty(a,0,{value:bad,enumerable:false}));
    return [log,a[0]];
}

export function immutableElementDefinitions() {
    const a=new Uint8Array(new Uint8Array([5]).buffer.sliceToImmutable());
    const log=[];
    const v={valueOf(){log.push('convert');return 8;}};
    log.push(Reflect.defineProperty(a,0,{value:v}));
    log.push(Object.defineProperty(a,0,{value:v})===a);
    log.push(Object.defineProperties(a,{0:{value:v}})===a);
    log.push(Reflect.set({},0,v,a));
    log.push(Reflect.set(a,0,v,new Proxy(a,{})));
    log.push(a[0]);
    return log;
}

export function typedDefinitionDuringConversion() {
    const results=[];
    for(const method of ['object','reflect','many','receiver']){
        for(const event of ['shrink','fixed','transfer']){
            const b=new ArrayBuffer(2,{maxByteLength:4});
            const a=event==='fixed'?new Uint8Array(b,0,2):new Uint8Array(b);
            const v={valueOf(){if(event==='transfer')b.transfer();else b.resize(1);return 42;}};
            let result;
            try {
                if(method==='reflect')result=Reflect.defineProperty(a,1,{value:v});
                if(method==='object')result=Object.defineProperty(a,1,{value:v})===a;
                if(method==='many')result=Object.defineProperties(a,{1:{value:v}})===a;
                if(method==='receiver')result=Reflect.set({},1,v,a);
            } catch(e) {result=e.name;}
            if(!b.detached)b.resize(2);
            results.push([method,event,result,a.length,a[1]]);
        }
    }
    return results;
}
