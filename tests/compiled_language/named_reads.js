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
