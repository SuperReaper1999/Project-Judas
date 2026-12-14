export function lookupChanges() {
    const base={x:2};
    const a={x:3,y:4}, b={y:5,x:6};
    const read=o=>o?.x;
    const trace=[a,b,a,b,undefined,null].map(read);
    delete a.x;
    a.z=20;
    trace.push(read(a),read(b));
    Object.setPrototypeOf(a,base);
    trace.push(read(a));
    let calls=0;
    Object.defineProperty(base,"x",{configurable:true,get(){calls++;return this.y+3;}});
    trace.push(read(a),read(a));
    Object.defineProperty(a,"x",{configurable:true,value:19});
    trace.push(read(a));
    Object.defineProperty(a,"x",{get(){return ++calls;}});
    const proxy=new Proxy(b,{get(t,k){calls++;return t[k]-2;}});
    trace.push(read(a),read(proxy),read(a));
    return [trace,calls];
}

export function receiverAndArguments() {
    const original={v:2,get fn(){target={v:9};return function(a){return this.v+a;};}};
    let target=original;
    const result=target.fn(target.v);
    const args=[];
    const source=[2,4,6];
    const values=source.map(function(v,i,...rest) {
        const capture=()=>[arguments[0],i,arguments[1],rest[0]===source];
        args.push(capture);
        if (i===0) {delete source[1];source[2]=8;}
        return v*3;
    });
    const extra=[];
    const sum=source.reduce(function(a,b) {
        extra.push(()=>[a,b,arguments[0],arguments[1]]);
        return a+b;
    },1);
    return [result,values,args.map(f=>f()),sum,extra.map(f=>f())];
}

export function methodMutation() {
    const x=[-4,-2,0,1,2];
    const old=Object.getOwnPropertyDescriptor(Math,"abs");
    const species=Object.getOwnPropertyDescriptor(Array,Symbol.species);
    const events=[];
    try {
        const calc=v=>Math.abs(v);
        const first=x.map(calc);
        Object.defineProperty(Math,"abs",{configurable:true,get(){
            events.push("abs");return v=>v+7;
        }});
        Object.defineProperty(Array,Symbol.species,{configurable:true,get(){
            events.push("species");return Array;
        }});
        const second=x.map(calc);
        const third=x.filter(v=>v>0);
        return [first,second,third,events];
    } finally {
        Object.defineProperty(Math,"abs",old);
        Object.defineProperty(Array,Symbol.species,species);
    }
}

export function spreadResults() {
    const kept=[1,,3];
    const existing=[...kept];
    const factory=()=>kept;
    const returned=[...factory()];
    const mapped=[...kept.map(x=>x*2)];
    const changed=[1,2];
    let hits=0;
    Object.defineProperty(changed,Symbol.iterator,{
        get() { hits++;return function*(){yield 42;yield this[1];}; }
    });
    const custom=[...changed];
    const list=[2,4,6];
    const unmodified=[...list];
    list[0]=10;
    return [existing,returned,mapped,Object.keys(mapped),Object.keys(kept),kept.length,
            custom,hits,list,unmodified,Math.hypot(...[3,4].map(x=>x))];
}

export function changingStores() {
    const log=[];
    const a={x:1,y:2}, b={y:8,x:3};
    function add(object,increment) { return object.x+=increment(); }
    const first=add(a,()=>5);
    const second=add(b,()=>{
        delete b.x;
        Object.defineProperty(b,"x",{
            get(){log.push("read");return 10;},
            set(v){log.push(v);},
            configurable:true
        });
        return 4;
    });
    const third=add(b,()=>7);
    const changed=b.x++;
    let current=a;
    current.x+=(current=b,2);
    const instance=Object.create({set x(v){log.push(["parent",this===instance,v]);}});
    Object.freeze(instance);
    instance.x=11;
    const proxy=new Proxy(a,{set(t,k,v){log.push(["set",k,v]); return Reflect.set(t,k,v);}});
    [proxy.x]=[23];
    const update=++proxy.x;
    a.y=0;
    a.y||=9;
    const big={x:9007199254740993n};
    const before=big.x++;
    const frozen={x:5};
    try {add(frozen,()=>{Object.freeze(frozen);return 4;});}
    catch(error){log.push(error.name);}
    const locked={x:3};
    Object.defineProperty(locked,"x",{writable:false});
    try {locked.x=4;} catch(error){log.push(error.name);}
    return [first,second,third,changed,update,a.x,a.y,String(before),String(big.x),log,frozen.x,locked.x];
}

export function wideProperties() {
    const proto={missing:"parent", get name(){return this.n;}};
    const o=Object.create(proto), symbol=Symbol("hidden");
    const read=v=>[v.name,v.missing,v.n,v[symbol],v.key15,v.key73,v.key300];
    o.n=6;
    const log=[read(o)];
    for (let i=0;i<155;i++) o["key"+i]=i;
    o[symbol]=64;
    o.name2="tail";
    log.push(read(o));
    for (let i=0;i<155;i+=3) delete o["key"+i];
    delete o.n;
    Object.defineProperty(o,"n",{value:15,configurable:true});
    Object.defineProperty(o,"key73",{get(){return this.n+1;},configurable:true});
    o.missing=24;
    log.push(read(o));
    delete o.missing;
    delete o[symbol];
    o.key300=777;
    log.push(read(o),Object.keys(o).slice(-6));
    const proxy=new Proxy(o,{get(t,k,r){return k==="missing"?"trap":Reflect.get(t,k,r);}});
    log.push(read(proxy),read(o));
    const array=[];
    for(let i=0;i<40;i++)Object.defineProperty(array,3*i,{value:i,configurable:true});
    for(let i=0;i<40;i+=2)delete array[3*i];
    log.push(Object.getOwnPropertyNames(array),array[57],array[60]);
    return log;
}

export function forwardArguments() {
    function show(a,b) {return [arguments.length,a,b,arguments[2]];}
    function pass(a,...rest) {return show(a,...rest);}
    const o={id:6,relay(...rest){return this.fn(...rest);},fn(n){return this.id+n;}};
    const log=[pass(),pass(2),pass(2,3,4),o.relay(7)];
    const original=Object.getOwnPropertyDescriptor(Array.prototype,Symbol.iterator);
    let reads=0;
    try {
        Object.defineProperty(Array.prototype,Symbol.iterator,{
            configurable:true,
            get(){reads++;return function*(){yield 62;yield this[0];};}
        });
        log.push(pass(4,8),o.relay(1));
    } finally {Object.defineProperty(Array.prototype,Symbol.iterator,original);}
    Object.defineProperty(o,"fn",{get(){reads++;return function(x){return this.id-x;};}});
    log.push(o.relay(2));
    const proxy=new Proxy(o,{get(t,k,r){if(k==="fn")reads++;return Reflect.get(t,k,r);}});
    log.push(proxy.relay(9));
    return [log,reads];
}

export function firstNamedWrite() {
    const log=[];
    class Entry {
        constructor(n){this.x=n;this.y=n+1;}
    }
    const read=()=>{const e=new Entry(3);return [Object.keys(e),e.x,e.y];};
    log.push(read());
    Object.defineProperty(Entry.prototype,'x',{configurable:true,
        set(v){log.push(['set',v]);Object.defineProperty(this,'y',{value:v,writable:false});}});
    try { read(); } catch(e){log.push(e.name);}
    delete Entry.prototype.x;
    const proto=new Proxy({},{
        set(t,k,v,r){log.push([k,v]);return Reflect.set(t,k,v,r);}
    });
    Object.setPrototypeOf(Entry.prototype,proto);
    log.push(read());
    const target=Object.preventExtensions({});
    try { target.missing=5; } catch(e){log.push(e.name);}
    let seen=0;
    const frozen=Object.freeze({set x(v){seen=v;}});
    const assigned=frozen.x=10;
    return [log,assigned,seen];
}

export function plainSpreadDescriptors() {
    const symbol=Symbol('tag'), nested={n:1};
    const input=Object.freeze({b:1,11:'second',2:'first',[symbol]:nested,
        ['__proto__']:17,a:4,c:5,d:6,e:7,f:8,g:9,h:10,i:11,j:12,k:13,l:14});
    const copy={...input,a:9,tail:true};
    const overwrite={a:88,...input};
    const keys=Reflect.ownKeys(copy).map(k=>k===symbol?'tag':k);
    const before=Object.getOwnPropertyDescriptor(copy,'b');
    copy.b=98;
    delete copy.k;
    copy[symbol].n++;
    return [keys,before,copy.b,input.b,copy.a,overwrite.a,copy.__proto__,
        Object.getPrototypeOf(copy)===Object.prototype,copy.tail,'k' in copy,
        copy[symbol]===nested,nested.n,copy.l];
}

export function enumerableReadOrder() {
    function run(operation) {
        const o={get a() {
            Object.defineProperty(this,'b',{enumerable:false});
            Object.defineProperty(this,'c',{enumerable:true});
            delete this.d;
            this.f=6;
            return 1;
        },b:2,c:3,d:4,e:5};
        Object.defineProperty(o,'c',{enumerable:false});
        return operation(o);
    }
    const fn=()=>{};
    let calls=0;
    Object.defineProperty(fn,'prototype',{enumerable:true,get(){return ++calls;}});
    const desc=Object.getOwnPropertyDescriptor(fn,'prototype');
    return [run(o=>Object.entries(o)),run(o=>Object.values(o)),
        run(o=>Reflect.ownKeys({...o})),run(o=>Reflect.ownKeys(Object.assign({},o))),
        typeof desc.get,calls,Object.values(fn),calls];
}
