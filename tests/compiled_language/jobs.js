// Both harnesses observe these arrays after the invocation's job checkpoint.
export function ordering() {
    const events=['start'];
    const p=new Promise((resolve,reject)=>{
        events.push('executor');
        resolve(3);
        reject(9);
        throw 8;
    });
    p.then(value=>{events.push(value); return value*2;}).then(value=>events.push(value));
    queueMicrotask(()=>{events.push('job'); queueMicrotask(()=>events.push('nested'));});
    p.then(()=>events.push('second'));
    events.push('end');
    return events;
}

export function adoption() {
    const events=[];
    const source={get then() {
        events.push('get');
        return function(yes,no) {
            events.push(this===source);
            yes({then(done){done(14);}});
            no(1);
            throw 2;
        };
    }};
    Promise.resolve(source).then(x=>events.push(x));
    Promise.resolve({get then(){throw 11;}}).catch(e=>events.push(e));
    const cap=Promise.withResolvers();
    cap.resolve(cap.promise);
    cap.promise.catch(error=>events.push(error instanceof TypeError));
    const cycle=Promise.resolve().then(()=>cycle);
    cycle.catch(error=>events.push(error instanceof TypeError));
    events.push('sync');
    return events;
}

export function collections() {
    const events=[];
    const a=Promise.withResolvers();
    const b=Promise.reject('no');
    Promise.all([a.promise,2,Promise.resolve(3)]).then(x=>events.push(['all',x]));
    Promise.allSettled([b,a.promise]).then(x=>events.push(['settled',x]));
    Promise.any([b,Promise.reject(19)]).catch(e=>events.push([e instanceof AggregateError,e.errors]));
    Promise.any([b,a.promise]).then(x=>events.push(['any',x]));
    Promise.race([a.promise,7]).then(x=>events.push(['race',x]));
    Promise.race([]).then(()=>events.push('unexpected'));
    Promise.all([]).then(x=>events.push(['empty',x]));
    Promise.any([]).catch(e=>events.push(['errors',e.errors]));
    a.resolve(1);
    return events;
}

export function cleanup() {
    const events=[];
    Promise.try((x,y)=>x+y,3,4).finally(()=>events.push('clean')).then(x=>events.push(x));
    Promise.try(()=>{throw 15;}).then().finally(()=>Promise.resolve(99)).catch(x=>events.push(x));
    Promise.reject(2).finally(()=>{throw 3;}).catch(x=>events.push(x));
    Promise.all(null).catch(e=>events.push(e instanceof TypeError));
    new Promise(()=>{throw 8;}).catch(e=>events.push(e));
    return events;
}

export function brands() {
    class Child extends Promise {}
    class Parent extends Promise { static get [Symbol.species](){return Promise;} }
    const child=Child.resolve(5);
    const events=[Object.prototype.toString.call(child),Child.resolve(child)===child,
        child.then() instanceof Child,Parent.resolve().then() instanceof Parent,
        Promise.resolve(child)===child,Object.keys(child),Object.keys(Promise.withResolvers())];
    for (const invalid of [()=>queueMicrotask(false),()=>new Promise(2),
        ()=>Promise.prototype.then.call(Object.create(Promise.prototype),()=>{})]) {
        try { invalid(); events.push(false); }
        catch (error) { events.push(error instanceof TypeError); }
    }
    child.then(value=>events.push(value));
    return events;
}

export function dispatch() {
    const events=[];
    const run=async function() {
        events.push(this===undefined);
        queueAsyncTask(async ()=>{ events.push('nested'); });
        events.push(await 7);
    };
    for (const bad of [null,()=>Promise.resolve(),async function*(){},run.bind(null),new Proxy(run,{})]) {
        try { queueAsyncTask(bad); events.push(false); }
        catch (error) { events.push(error instanceof TypeError); }
    }
    events.push(queueAsyncTask(run)===undefined);
    queueMicrotask(()=>events.push('peer'));
    events.push('sync');
    return events;
}

export function setupOrder() {
    const events=[];
    const after=queueAsyncTask.after;
    const ready=function() {
        events.push(this===undefined,arguments.length,'first');
        after(()=>{ events.push('last'); });
        queueMicrotask(()=>events.push('next'));
    };
    for (const bad of [null,async ()=>{},function*(){},async function*(){},ready.bind(null),new Proxy(ready,{})]) {
        try { after(bad); events.push(false); }
        catch (error) { events.push(error instanceof TypeError); }
    }
    events.push(after(ready)===undefined);
    queueAsyncTask(async ()=>{
        events.push('start');
        queueAsyncTask(async ()=>{ events.push(await 9); });
        after(()=>{ events.push('second'); });
        events.push(await 7);
    });
    queueMicrotask(()=>events.push('peer'));
    return events;
}
