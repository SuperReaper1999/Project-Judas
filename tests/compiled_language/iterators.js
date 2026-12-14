export function symbolKeys() {
    const a=Symbol('id'), b=Symbol('id'), c=Symbol.for('key'), d=Symbol();
    const obj={visible:1,[a]:4,[c]:7,[b]:8};
    const subset={...obj};
    const {[a]:x,...others}=obj;
    const same=Symbol.for('key');
    const keys=Reflect.ownKeys(obj).map(String);
    Object.defineProperty(obj,d,{value:23});
    const errors=[];
    for (const f of [()=>''+a,()=>+c,()=>Symbol.keyFor('x'),()=>new Symbol('id')]) {
        try { f(); } catch(e) { errors.push(e.name); }
    }
    return [a===b, typeof a, String(a),a.toString(),a.description,typeof d.description,
        same===c,Symbol.keyFor(a),Symbol.keyFor(c),keys,Object.keys(obj),Object.getOwnPropertyNames(obj),
        Object.getOwnPropertySymbols(obj).map(v=>obj[v]),Object.assign({},obj)[c],subset[a],x,others[b],
        a in others, Object.hasOwn(obj,b), Object.getOwnPropertyDescriptor(obj,d).value,JSON.stringify(obj),
        JSON.stringify([a,b,d]),errors];
}

export function customIteration() {
    const trace=[];
    class Route {
        constructor(count) { this.count=count; }
        get [Symbol.toStringTag]() { return 'Route'; }
        [Symbol.iterator]() {
            let i=0;
            const length=this.count;
            trace.push('start');
            return {
                next() { return {value:++i*3,done:i>length}; },
                return() { trace.push('closed '+i); return {done:true}; }
            };
        }
    }
    const route=new Route(4);
    const complete=[...route];
    const doubled=Array.from(route,x=>2*x);
    const [a,,b]=route;
    const [h,...t]=route;
    for (const p of route) { if(p===6) break; }
    function first() { for (const p of route) return p; }
    const value=first();
    try { for (const p of route) { throw new Error('failed '+p); } }
    catch(e) { trace.push(e.message); }
    return [complete,doubled,a,b,h,t,value,trace,Object.prototype.toString.call(route),
        [...new Set(route)], [...'a🙂b'],typeof [][Symbol.iterator],typeof new Map()[Symbol.iterator]];
}

export function overrideIteration() {
    const arr=[0,1,2];
    arr[Symbol.iterator]=function() {return [4,5].values();};
    const failures=[];
    for (const v of [{[Symbol.iterator]:()=>null},{[Symbol.iterator]:()=>({})},
            {[Symbol.iterator]:()=>({next:()=>1})},{[Symbol.iterator]:42}]) {
        try { [...v]; } catch(e) { failures.push(e.name); }
    }
    const cursor=[1,2,3].values();
    cursor.next();
    const original=[...arr];
    const mapped=arr.map(x=>x+1);
    return [original,mapped,[...cursor],cursor.next().done,failures,Array.from(arr),
        Array.from(new Uint16Array(arr)),new Set(arr).size];
}

export function overrideCursor() {
    const log=[], map=new Map([[0,'a'],[1,'b'],[2,'c']]);
    const it=map.values(), next=it.next;
    let reads=0;
    Object.defineProperty(it,'next',{get(){
        log.push('next '+ ++reads);
        return function(){const item=next.call(this);log.push(item.value);return item;};
    }});
    it.return=function(){log.push('close '+(this===it));return {};};
    for (const value of it) { if (value==='b') break; }
    const rest=[...it];
    const redirected=map.values();
    redirected[Symbol.iterator]=()=>[7,8].values();
    const changed=[...redirected];
    const cursor=[1,2,3].values();
    cursor.return=function(){log.push('array');return {};};
    const [first]=cursor;
    return [log,rest,changed,first,cursor.next().value];
}

export function overrideCursorPrototype() {
    const map=new Map([[3,9],[4,16]]);
    const proto=Object.getPrototypeOf(map.values()), raw=proto.next;
    const traces=[];
    try {
        proto.next=function(){
            const item=raw.call(this);
            if (!item.done) item.value+=100;
            return item;
        };
        const live=map.values(), seen=[];
        for (const item of live) { seen.push(item); proto.next=raw; }
        traces.push(seen);
        delete proto.next;
        const deleted=map.values();
        traces.push(typeof deleted.next);
        try { for (const item of deleted) traces.push(item); } catch(e) { traces.push(e.name); }
        traces.push(raw.call(deleted).value);
    } finally { proto.next=raw; }
    return traces;
}

export function replaceArrayNext() {
    const proto=Object.getPrototypeOf([].values()), next=proto.next;
    function joined(...nums) { return nums.join(' '); }
    function forward(...nums) { return joined(...nums); }
    let spread,passed,values,total;
    try {
        proto.next=function(){
            const item=next.call(this);
            if (!item.done) item.value*=2;
            return item;
        };
        spread=[...[1,2,3]];
        passed=forward(4,5);
        values=[];
        for(const value of [4,5]) values.push(value);
        const a=[3,4];
        total=Math.hypot(...a.map(x=>x));
    } finally { proto.next=next; }
    return [spread,passed,values,total];
}

export function lateArrayClose() {
    const input=[11,12,13],log=[];
    const proto=Object.getPrototypeOf([].values());
    const next=proto.next;
    let kept;
    try {
        for(const x of input) {
            log.push(x);
            // The producer must keep its original next, but an early
            // close must see this new accessor and a genuine cursor.
            Object.defineProperty(proto,'return',{configurable:true,get(){
                kept=this;
                log.push(next.call(this).value);
                return function(){log.push(this===kept);return {};};
            }});
            proto.next=()=>{throw 'replacement';};
            break;
        }
        log.push(next.call(kept).value,next.call(kept).done);
    } finally {
        proto.next=next;
        delete proto.return;
    }
    return log;
}

export function arrayLoopMutations() {
    const log=[],a=[1,2,3],custom={1:71};
    Object.setPrototypeOf(custom,Array.prototype);
    for(const x of a) {
        log.push(x);
        if(x===1) {
            delete a[1];
            Object.setPrototypeOf(a,custom);
            a.push(4);
            a[Symbol.iterator]=function*(){yield 15;};
        }
        if(x===71)Object.defineProperty(a,2,{get(){log.push('access');return 6;}});
    }
    for(const x of a)log.push(x);
    const b=[4,5,6,7];
    for (const x of b){log.push(x);b.length=1;}
    return log;
}

export function failedArrayIteration() {
    const log=[],proto=Object.getPrototypeOf([].values()),a=[1,2,3];
    try {
        proto.return=function(){log.push('close');throw 'closing';};
        Object.defineProperty(a,1,{get(){throw 'read';}});
        try{for(const x of a)log.push(x);}catch(e){log.push(e);}
        try{for(const x of a)throw 'body';}catch(e){log.push(e);}
        try{for(const x of a)break;}catch(e){log.push(e);}
    } finally {delete proto.return;}
    return log;
}
