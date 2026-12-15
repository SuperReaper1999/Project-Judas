export function awaits() {
    const events=[];
    async function run(x) {
        events.push('before');
        const y=await x;
        events.push(y);
        return await Promise.resolve(y+2);
    }
    const pending=run(6);
    events.push(pending instanceof Promise);
    pending.then(x=>events.push(x));
    queueMicrotask(()=>events.push('queued'));
    return events;
}

export function failures() {
    const events=[];
    async function guard() {
        try { await Promise.reject('rejected'); }
        catch (e) { events.push(e); return 11; }
        finally { events.push(await 5); }
    }
    async function bad(x=(()=>{throw 7;})()) { return x; }
    guard().then(x=>events.push(x));
    bad().catch(e=>events.push(e));
    (async ()=>{throw 3;})().catch(e=>events.push(e));
    events.push('sync');
    return events;
}

export function methods() {
    const events=[];
    class Base { value() { return 2; } }
    class Child extends Base {
        #x=3;
        async add(y) {
            const plus=async n=>(await n)+this.#x;
            const a=await plus(y);
            return [a+super.value(),this.#x,arguments[0]];
        }
    }
    const child=new Child();
    events.push(Object.prototype.toString.call(child.add),child.add.length);
    child.add(4).then(value=>events.push(value));
    return events;
}

export function loops() {
    const events=[];
    const total=async values=>{
        let sum=0;
        for (const item of values) sum+=await item;
        return sum;
    };
    total([1,Promise.resolve(2),{then(done){done(4);}}]).then(x=>events.push(x));
    return events;
}

export function inputs() {
    const events=[];
    const source={
        [Symbol.asyncIterator]() {
            let n=0;
            return {
                next(){events.push(n); return Promise.resolve({value:++n,done:n>2});},
                return(){events.push('closed');return Promise.resolve({done:true});}
            };
        },
        [Symbol.iterator]() { throw 'wrong protocol'; }
    };
    class Result extends Array {}
    const inputs=[
        Array.fromAsync([1,Promise.resolve(2)],async (x,i)=>x*2+i),
        Array.fromAsync({length:2,0:Promise.resolve(9)},function(x){return x??this.fill;},{fill:3}),
        Array.fromAsync.call(Result,source).then(out=>[out instanceof Result,...out]),
        Array.fromAsync(source,()=>{throw 19;}).catch(x=>x),
        Array.fromAsync(null).catch(e=>e instanceof TypeError)
    ];
    Promise.all(inputs).then(values=>events.push(values));
    return events;
}

export function resources() {
    const events=[];
    const original=new AsyncDisposableStack();
    original.use({[Symbol.dispose](){events.push('sync');}});
    const resource={
        async [Symbol.asyncDispose]() {events.push(await 'async');},
        [Symbol.dispose]() {events.push('wrong');}
    };
    original.use(resource);
    resource[Symbol.asyncDispose]=()=>events.push('changed');
    original.adopt(12,x=>events.push(x));
    original.defer(()=>{events.push('last');});
    const stack=original.move();
    events.push(original.disposed,stack.disposed);
    const done=stack[Symbol.asyncDispose]();
    events.push(stack.disposed);
    try { stack.use(null); } catch (e) { events.push(e instanceof ReferenceError); }
    done.then(()=>stack.disposeAsync()).then(()=>events.push('done'));
    return events;
}

export function disposalErrors() {
    const events=[];
    const stack=new AsyncDisposableStack();
    stack.defer(()=>{throw 'first';});
    stack.defer(()=>Promise.reject('last'));
    stack.disposeAsync().catch(e=>events.push(e instanceof SuppressedError,e.error,e.suppressed));
    return events;
}

export function iteratorClosure() {
    const events=[];
    const source={
        [Symbol.iterator]() {return this;},
        next() {return {done:true};},
        return() {events.push('closed');return {done:true};}
    };
    Array.fromAsync(source).then(array=>events.push(array.length));
    return events;
}

export function arrayFromAsyncIntrinsicLength() {
    const events={settled:false,log:[],results:[]};
    const savedArray=Array;
    const savedTrunc=Math.trunc;
    const savedMax=Math.max;
    const savedMin=Math.min;
    const from=Array.fromAsync;
    let normal;
    try {
        Math.trunc=()=>{events.log.push('trunc override');return 0;};
        Math.max=()=>{events.log.push('max override');return 0;};
        Math.min=()=>{events.log.push('min override');return 0;};
        const input={get length(){events.log.push('length');return 2;},0:5,1:8};
        normal=from.call(savedArray,input);
    } finally {
        Math.trunc=savedTrunc;
        Math.max=savedMax;
        Math.min=savedMin;
    }
    Promise.all([normal]).then(values=>{
        events.results=values.map(x=>[savedArray.isArray(x),x.length,x[0],x[1]]);
        events.settled=true;
    },error=>{events.results=[error.name];events.settled=true;});
    return events;
}
