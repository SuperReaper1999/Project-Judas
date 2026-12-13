function* samples(seed) {
    const amount=yield seed;
    yield seed+amount;
    return amount*3;
}

export function resume() {
    const cursor=samples(4);
    const a=cursor.next(100);
    const b=cursor.next(7);
    const c=cursor.next();
    return [a,b,c,cursor.next(),cursor.return(19),[...samples(2)]];
}

export function nested() {
    const events=[];
    function* counted(n) {
        events.push('started');
        try {
            for (let i=0;i<n;i++) yield i+4;
        } finally { events.push('closed'); }
        return n*2;
    }
    function* sequence() {
        const total=yield* counted(3);
        yield total;
        yield* [10,11,12];
        return 100;
    }
    const a=sequence(), first=a.next();
    const end=a.return('done');
    const before=events.length;
    const b=[...sequence()];
    const [h]=counted(3);
    for(const n of counted(4)) { if(n>4) break; }
    return [first,end,before,b,h,events];
}

export function exceptional() {
    let closed=0;
    function* handle() {
        try {
            const x=yield 12;
            yield x+12;
        } catch(error) {
            yield error.message;
        } finally {
            closed++;
            yield 'cleanup';
        }
        return 'done';
    }
    const a=handle(),b=handle(),c=handle();
    let caught;
    try { c.throw('failed'); } catch (x) { caught=x; }
    const trace=[a.next(),a.throw(new Error('sent')),a.next(),a.next(),a.next(),
        b.next(),b.return(88),b.next(),b.next(),caught,c.next()];
    return [trace,closed];
}

export function iterables() {
    class Batch {
        constructor(values) { this.values=values; }
        *[Symbol.iterator]() {
            for (const item of this.values) {
                if (item%2) continue;
                yield item*2;
            }
        }
    }
    const b=new Batch([2,3,4,5,6,7,8]);
    const obj={initial:5,*steps(n=2) { for(let i=0;i<n;i++) yield this.initial+i; }};
    return [[...b],Array.from(b,v=>v*10),[...obj.steps()],[...obj.steps(4)]];
}

export function retained() {
    const history=[];
    const path=function* (value) {
        let step=value;
        while (step<7) {
            const delta=yield step;
            history.push(delta);
            step+=delta??1;
        }
        return step;
    };
    const a=path(2),b=path(5);
    return [[a.next(),b.next(),a.next(2),a.next(1),b.next(4),a.next(5)],history];
}

export function originalArguments() {
    function* sequence(value) {
        yield arguments.length;
        yield arguments[0];
        const initial = () => arguments[1];
        yield initial();
        const properties = {arguments,meta:{arguments:'original'}};
        yield [properties.arguments[0],properties.meta.arguments];
        const f = function(a) { return arguments[0]+a; };
        return [value,f(3)];
    }
    const it = sequence(11,17);
    return [it.next(),it.next(),it.next(),it.next(),it.next()];
}

export function loopCapture() {
    function* steps() {
        const views=[];
        for (let i=0;i<3;i++) {
            views.push(()=>i);
            yield i;
        }
        return views.map(fn=>fn());
    }
    const iterator = steps();
    return [iterator.next(),iterator.next(),iterator.next(),iterator.next()];
}

export function controlTransfer() {
    const trace=[];
    function* child() {
        try { trace.push('a'); yield 2; trace.push('b'); }
        finally { trace.push('inner'); }
    }
    function* outer() {
        try {
            yield* child();
        } catch(e) { yield ['caught',e.name]; }
        finally { trace.push('outer'); }
    }
    const a=outer(), b=outer();
    const x=[a.next(),a.throw(new TypeError('oops')),a.next(),b.next(),b.return(33),b.next()];
    function* self() { yield 1; recursive.next(); }
    const recursive=self();
    recursive.next();
    try { recursive.next(); } catch(e) { trace.push(e.name); }
    return [x,trace];
}

export function suspendedPrivate() {
    class Wallet {
        #total=3;
        get #double(){return this.#total*2;}
        set #double(v){this.#total=v/2;}
        #add(n){this.#total+=n;return this.#total;}
        *balance(other) {
            const $judasPrivate0=5;
            const self=this;
            const known=()=>#total in other;
            const amount=function(x){return x.#double;};
            yield [this.#double,$judasPrivate0,known(),other?.#total];
            this.#total+=yield this.#total;
            this.#double=yield this.#double;
            yield this.#add(yield amount(self));
            try { yield other.#total; }
            finally {this.#total++;}
        }
        get value(){return this.#total;}
        static #num=6;
        static *values(){ yield this.#num; this.#num+=yield 0; return this.#num; }
    }
    const first=new Wallet(), second=new Wallet();
    const cur=first.balance(second);
    const sequence=[cur.next(),cur.next(),cur.next(5),cur.next(20),cur.next(4),cur.next(),cur.return(18)];
    const bad=second.balance(null);
    try { sequence.push(bad.next()); } catch(e){ sequence.push(e.name); }
    sequence.push(bad.return());
    const shared=Wallet.values();
    return [sequence,first.value,second.value,shared.next(),shared.next(),shared.next(21)];
}

export function suspendedSuper() {
    const log=[], key=Symbol('adjust');
    class Parent {
        static get tag(){return this.label;}
        get x(){ log.push(["get",this.value]); return this.value; }
        set x(n){ log.push(["set",this.value,n]);this.value=n; }
        get adjust(){log.push("callee");return this[key];}
        [key](n){return this.value+n;}
    }
    class Child extends Parent {
        value=2;
        static label="child";
        static *tags(){yield super.tag;}
        *run(){
            const read=()=>super.x;
            const which=()=>{log.push("key");return "x";};
            yield read();
            super[which()]+=yield "increment";
            yield super.adjust(yield "offset");
            yield super[key](4);
            yield super[yield "name"];
            return super.x++;
        }
    }
    const c=new Child(), g=c.run();
    const trace=[g.next(),g.next(),g.next(3),g.next(7),g.next(),g.next(),g.next("x"),g.next()];
    const obj={__proto__:{show(){return this.label;}},label:17,*show(){yield super.show();}};
    return [trace,log,c.value,[...Child.tags()],[...obj.show()]];
}

export function suspensionOrder() {
    const log=[];
    class Base {
        get q(){log.push("old get");return 5;}
        set q(v){log.push(["old set",v]);}
    }
    class Derived extends Base {
        *run(){
            const id={toString(){log.push("key");return "q";}};
            super[id]+=yield "waiting";
            return super.q;
        }
    }
    const it=new Derived().run(), first=it.next();
    Object.setPrototypeOf(Derived.prototype,{
        get q(){log.push("new get");return 42;},
        set q(v){log.push(["new set",v]);}
    });
    const later=it.next(7);
    return [first,later,log];
}
