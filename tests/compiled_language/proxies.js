function outcome(action) {
    try { return action(); }
    catch (e) { return e.name; }
}

export function proxyForwarding() {
    const log=[];
    const sym=Symbol("private");
    const data={n:1,[sym]:6,get x() { return this.n*2; }};
    const p=new Proxy(data,{
        get(t,k,r){log.push("get "+String(k));return Reflect.get(t,k,r);},
        set(t,k,v,r){log.push("set "+k);return Reflect.set(t,k,v,r);},
        defineProperty(t,k,d){log.push("define "+k);return Reflect.defineProperty(t,k,d);},
        deleteProperty(t,k){log.push("delete "+k);return Reflect.deleteProperty(t,k);},
        has(t,k){log.push("has "+k);return Reflect.has(t,k);}
    });
    const before=p.x;
    p.n+=3;
    p.extra=8;
    const check="extra" in p;
    delete p.extra;
    return [before,p.x,p[sym],check,"extra" in p,data.n,log];
}

export function proxyEnumeration() {
    const target={first:1,second:2};
    const p=new Proxy(target,{
        ownKeys(t) {return Reflect.ownKeys(t).reverse();},
        getOwnPropertyDescriptor(t,k) {
            const desc=Reflect.getOwnPropertyDescriptor(t,k);
            if (desc && k==="first") desc.enumerable=false;
            return desc;
        }
    });
    return [Object.keys(p),Object.entries(p),Reflect.ownKeys(p),Object.hasOwn(p,"first"),
        Object.getOwnPropertyDescriptors(p),{...p},JSON.stringify(p)];
}

export function proxyCalls() {
    function Multiply(n) { this.n=n;return this.n*2; }
    const calls=new Proxy(Multiply,{
        apply(t,receiver,args) { return Reflect.apply(t,receiver,args)+1; },
        construct(t,args,ctor) { return Reflect.construct(t,[args[0]+3],ctor); }
    });
    const receiver={};
    const instance=new calls(8);
    const pair=Proxy.revocable(x=>x-1,{});
    const before=pair.proxy(12);
    pair.revoke();
    pair.revoke();
    return [calls.call(receiver,5),receiver.n,instance.n,instance instanceof Multiply,
        instance instanceof calls,before,typeof pair.proxy,outcome(()=>pair.proxy(12)),
        outcome(()=>new pair.proxy()),outcome(()=>pair.proxy.length)];
}

export function proxyArrayAndPrototype() {
    const events=[];
    const p=new Proxy([1,,3],{get(t,k,r){events.push(String(k));return Reflect.get(t,k,r);}});
    const a=[Array.isArray(p),[...p],p.map(x=>x+2),JSON.stringify(p),[0].concat(p),[p].flat()];
    const base={value:12};
    const t={};
    const q=new Proxy(t,{
        getPrototypeOf(target) {return Reflect.getPrototypeOf(target);},
        setPrototypeOf(target,proto){return Reflect.setPrototypeOf(target,proto);},
        isExtensible(target) {return Reflect.isExtensible(target);},
        preventExtensions(target) {return Reflect.preventExtensions(target);}
    });
    Object.setPrototypeOf(q,base);
    Object.preventExtensions(q);
    return [a,events,q.value,base.isPrototypeOf(q),Object.getPrototypeOf(q)===base,
        Object.isExtensible(q),Reflect.setPrototypeOf(q,null),Reflect.set(q,"x",2)];
}

export function proxyInvariants() {
    const locked=Object.freeze({x:1});
    const traps={
        get(){return 2;},set(){return true;},has(){return false;},deleteProperty(){return true;},
        getPrototypeOf(){return null;},setPrototypeOf(){return true;},
        getOwnPropertyDescriptor(){return undefined;},defineProperty(){return true;},
        ownKeys(){return [];},isExtensible(){return true;}
    };
    const p=new Proxy(locked,traps);
    return [outcome(()=>p.x),outcome(()=>Reflect.set(p,"x",2)),outcome(()=>"x" in p),
        outcome(()=>delete p.x),outcome(()=>Object.keys(p)),outcome(()=>Object.isExtensible(p)),
        outcome(()=>Object.getPrototypeOf(p)),outcome(()=>Object.setPrototypeOf(p,null)),
        outcome(()=>Object.getOwnPropertyDescriptor(p,"x")),
        outcome(()=>Reflect.defineProperty(p,"x",{value:2})),
        outcome(()=>Reflect.ownKeys(new Proxy({}, {ownKeys(){return ["x","x"];}}))),
        outcome(()=>Object.preventExtensions(new Proxy({}, {preventExtensions(){return true;}}))),
        outcome(()=>new Proxy(1,{})),outcome(()=>Proxy({},{}))];
}

export function customArrayResults() {
    const trace=[];
    class Output {
        constructor(length) {
            trace.push("new "+length);
            return new Proxy(this,{defineProperty(t,k,d) {
                trace.push("define "+k);
                return Reflect.defineProperty(t,k,d);
            }});
        }
    }
    class Input extends Array {
        static get [Symbol.species]() {trace.push("species");return Output;}
    }
    const a=new Input(1,2,3);
    delete a[1];
    const b=a.map(x=>{trace.push("map "+x);return x+1;});
    const c=a.filter(x=>x>1);
    const d=a.slice(1);
    const e=a.concat([4]);
    return [b instanceof Output,b,c,d,e,trace];
}

export function arrayReentry() {
    const trace=[];
    const a=[1,2,3,4];
    a.constructor={get [Symbol.species](){trace.push("species");a.length=0;return Array;}};
    const removed=a.splice(1,{valueOf(){trace.push("count");return 2;}},5);
    const b=[1,2,3,4];
    b.copyWithin(0,{valueOf(){trace.push("copy");b.length=2;return 1;}},4);
    const c=[1,2,3];
    c.fill(7,{valueOf(){trace.push("start");c.length=0;return 1;}},
        {valueOf(){trace.push("end");return 3;}});
    const d=[6,7];
    const changed=d.map((x,i)=>{
        if (!i) Object.defineProperty(d,"1",{get(){trace.push("get");return 12;}});
        return x;
    });
    return [trace,a,removed,0 in removed,b,c,changed];
}

export function proxyCopyOrder() {
    function run(mode) {
        const log=[],symbol=Symbol('copy');
        const source={a:1,b:2,c:3,[symbol]:4};
        const label=k=>k===symbol?'S':k;
        const proxy=new Proxy(source,{
            ownKeys(t) {log.push('keys');return Reflect.ownKeys(t);},
            getOwnPropertyDescriptor(t,k) {
                log.push('desc '+label(k));
                return Reflect.getOwnPropertyDescriptor(t,k);
            },
            get(t,k) {
                log.push('read '+label(k));
                if(k==='a')delete t.b;
                return t[k];
            }
        });
        let result;
        if(mode===0)result={...proxy};
        if(mode===1)result=Object.assign({set a(v){
            log.push('write '+v);
            Object.defineProperty(source,'c',{enumerable:false});
        }},proxy);
        if(mode===2) {
            const {c,[symbol]:s,...other}=proxy;
            log.push(c,s);
            result=other;
        }
        if(mode===3)result=Object.entries(proxy);
        if(mode===4)result=Object.values(proxy);
        return [log,Reflect.ownKeys(result).map(label),result[symbol],result];
    }
    return [0,1,2,3,4].map(run);
}
