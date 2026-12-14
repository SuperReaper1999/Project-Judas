// The engine checkpoints the queue before the harness serialises events.
export function sources() {
    const events=[];
    async function consume() {
        const captures=[];
        for await (const [i,n] of [Promise.resolve([1,5]),[2,8]]) {
            captures.push(()=>i+n);
        }
        events.push(captures.map(fn=>fn()));
        let n=0;
        const source={
            [Symbol.asyncIterator]() { return this; },
            get next() {
                events.push('next');
                return function(){return Promise.resolve({value:++n,done:n>4});};
            },
            async return() { events.push(await 'closed');return {done:true}; },
            [Symbol.iterator]() { throw 'wrong protocol'; }
        };
        for await (const value of source) {
            events.push(value);
            if (value===2) break;
        }
        events.push('end');
    }
    consume().catch(error=>events.push(error.name));
    return events;
}

export function abruptExit() {
    const events=[];
    async function first(input) {
        for await (const entry of input) {
            if (entry<0) throw 'body';
            return entry;
        }
    }
    async function check() {
        for (const value of [3,-1]) {
            const source={
                [Symbol.asyncIterator]() { return this; },
                next(){return {value,done:false};},
                return(){events.push('close');return Promise.reject('close failed');}
            };
            try { events.push(await first(source)); }
            catch (error) {events.push(error);}
        }
        try { await first([Promise.reject('value failed')]); }
        catch (error) {events.push(error);}
    }
    check();
    return events;
}

export function disposal() {
    const events=[];
    async function use() {
        using first={[Symbol.dispose](){events.push(1);}};
        await using second={async [Symbol.asyncDispose](){events.push(await 2);}};
        await using third={[Symbol.dispose](){events.push(3);}};
        await using empty=null;
        events.push('body');
        return 4;
    }
    use().then(value=>events.push(value));
    events.push('sync');
    return events;
}

export function suppression() {
    const events=[];
    async function use() {
        await using outer={[Symbol.asyncDispose](){return Promise.reject('outer');}};
        await using inner={[Symbol.asyncDispose](){throw 'inner';}};
        throw 'body';
    }
    use().catch(e=>events.push(e instanceof SuppressedError,e.error,e.suppressed.error,e.suppressed.suppressed));
    return events;
}

export function invalidSteps() {
    const events=[];
    async function first(source) {
        try { for await (const x of source) return x; }
        catch (error) { return error.name; }
    }
    const invalid={ [Symbol.asyncIterator](){return this;}, next(){return Promise.resolve(3);} };
    const badClose={ [Symbol.asyncIterator](){return this;}, next(){return {value:4,done:false};},
        return(){return Promise.resolve(7);} };
    Promise.all([first(invalid),first(badClose)]).then(errors=>events.push(errors));
    return events;
}
