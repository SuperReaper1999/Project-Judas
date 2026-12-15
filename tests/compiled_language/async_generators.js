async function* sequence(events) {
    events.push('entered');
    const received=yield Promise.resolve(1);
    events.push(received);
    yield await 2;
    return Promise.resolve(3);
}

export function queued() {
    const events=[];
    const stream=sequence(events);
    events.push('created',stream[Symbol.asyncIterator]()===stream);
    const requests=[stream.next(0),stream.next(9),stream.next(),stream.next()];
    Promise.all(requests).then(steps=>events.push(steps));
    events.push('sent');
    return events;
}

export function cancellation() {
    const events=[];
    async function* values() {
        try {
            try { yield 1; }
            catch (reason) { yield reason; }
        } finally { events.push(await 'cleanup'); }
    }
    const g=values();
    Promise.all([g.next(),g.throw('caught'),g.return(Promise.resolve(4)),g.next()])
        .then(steps=>events.push(steps));
    return events;
}

export function delegation() {
    const events=[];
    async function* inner() { yield 2; return 3; }
    async function* outer() {
        yield* [Promise.resolve(1)];
        const result=yield* inner();
        yield result;
    }
    async function collect() {
        for await (const value of outer()) events.push(value);
        events.push('done');
    }
    collect().catch(e=>events.push(e.name));
    return events;
}

export function instance() {
    const events=[];
    class Source {
        #value=7;
        async *read(x) {
            yield await x+this.#value;
            yield arguments[0];
        }
    }
    const o=new Source();
    const stream=o.read(5);
    const tag=x=>Object.prototype.toString.call(x);
    events.push(tag(o.read),tag(stream),stream instanceof o.read,
        Object.getPrototypeOf(stream)===o.read.prototype);
    Array.fromAsync(stream).then(items=>events.push(items));
    return events;
}

export function failures() {
    const events=[];
    async function* fail() { yield Promise.reject('failure'); }
    const g=fail();
    const other=fail();
    Promise.allSettled([g.next(),g.next(),g.throw(5),g.return(6),other.return(7),other.next()])
        .then(results=>events.push(results));
    return events;
}

const add=async (x,y)=>x+y;
export function arithmeticHelper() {
    const events=[];
    const result=add(1,2);
    events.push(result instanceof Promise);
    result.then(value=>events.push(value));
    return events;
}

export function delegatedReturn() {
    const events=[];
    async function* child() { yield 1; yield 2; }
    async function* parent() { yield* child(); yield 3; }
    const stream=parent();
    Promise.all([stream.next(),stream.return(6),stream.next()]).then(steps=>events.push(steps));
    return events;
}

export function scopedClose() {
    const events=[];
    async function* source() {
        try { yield 7; yield 9; }
        finally { events.push(await 'released'); }
    }
    async function consume() {
        await using stream=source();
        events.push((await stream.next()).value);
    }
    consume().then(()=>events.push('done'),error=>events.push(error.name));
    return events;
}

export function borrowedClose() {
    async function* empty() {}
    const close=empty()[Symbol.asyncDispose];
    const events=[];
    const receiver={return(...args){
        events.push(this===receiver,args.length);
        return {then(yes){events.push('wait');yes(42);}};
    }};
    const calls=[receiver,{}, {get return(){throw 'lookup';}},
        {return(){throw 'call';}}, {return(){return Promise.reject('later');}}, {return:3}];
    Promise.all(calls.map(item=>close.call(item).then(
        value=>value===undefined,error=>error instanceof TypeError?'TypeError':error)))
        .then(values=>events.push(values));
    events.push('sync');
    return events;
}

// Fully drain requests queued around a rejection and an early return.
export function requestQueue() {
    const out=[[],[],[]];
    async function* fail(){ yield Promise.reject('bad'); }
    async function* end(){ return await 1; }
    const a=fail(), b=end(), c=end();
    const requests=[[a.next(),a.next(),a.throw(5),a.return(6)],
        [b.return(7),b.next()], [c.next(),c.next(),c.next(),c.next()]];
    requests.forEach((queue,i)=>queue.forEach((p,j)=>
        p.then(step=>out[i][j]=[step.done,step.value],error=>out[i][j]=['error',error])));
    return out;
}
