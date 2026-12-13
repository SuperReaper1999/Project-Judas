export function lazyRange() {
    const visits=[];
    function* values() {
        try { for(let i=0;i<12;++i) {visits.push(i);yield i;} }
        finally {visits.push('closed');}
    }
    const source=values();
    const flow=source.drop(1).filter((x,i)=>x%2&&i<7).map((x,i)=>x+i).take(2);
    const before=visits.slice();
    const first=flow.next();
    const middle=visits.slice();
    const rest=flow.toArray();
    return [source instanceof Iterator,Iterator.from(source)===source,flow instanceof Iterator,
        flow[Symbol.iterator]()===flow,before,first,middle,rest,visits,flow.next(),
        Object.prototype.toString.call(flow),Object.prototype.toString.call(source)];
}

export function consuming() {
    const entries=[];
    const sum=[1,2,3].values().reduce((n,x,i)=>{entries.push(i);return n+x;});
    const picked=[2,4,6].values().find((x,i)=>x===2*i+2&&i>0);
    const all=[1,2,3].values().every(x=>x<4);
    const some=new Set([1,4,7]).values().some(x=>x>5);
    const seen=[];
    Iterator.from('a🙂b').forEach((v,i)=>seen.push([v,i]));
    const keys=new Map([['x',1],['y',2]]).keys().toArray();
    return [entries,sum,picked,all,some,seen,keys,Iterator.from([1,NaN,3]).includes(NaN),
        Iterator.from([1,null,undefined,4]).join('/'),[3,4].values().reduce((n,x,i)=>n+x+i,2),
        [].values().every(Boolean),[].values().some(Boolean),[].values().find(Boolean)];
}

export function batches() {
    const values=[1,2,3,4,5];
    return [values.values().chunks(2).toArray(),values.values().windows(3).toArray(),
        values.values().windows(10,'allow-partial').toArray(),values.values().windows(10).toArray(),
        values.values().windows(1).toArray(),[].values().windows(1,'allow-partial').toArray(),
        new Uint8Array([3,4,5]).values().map(x=>x*2).toArray(),
        [...'a2a3'.matchAll(/a(\d)/g).map(m=>+m[1])]];
}

export function iteratorClosing() {
    const log=[];
    function* stream(name) {
        try {yield 1;yield 2;yield 3;} finally {log.push(name);}
    }
    const outer=stream('outer').flatMap(v=>stream('nested '+v));
    for (const x of outer) {log.push(x);break;}
    const stop=stream('stop').take(0);
    const value=stop.next();
    const step=stream('first').find(x=>x===1);
    const broken=stream('error').map(()=>{throw new TypeError('stop');});
    try { broken.next(); } catch (e) {log.push(e.name);}
    const after=broken.next();
    const disposable=stream('dispose');
    disposable.next();
    disposable[Symbol.dispose]();
    disposable[Symbol.dispose]();
    return [log,value,step,after];
}

export function wrapping() {
    const log=[];
    const raw={ i:0,next() {log.push('n');return {done:this.i===3,value:this.i++};},
        return(){log.push('r');return {done:true,value:32};} };
    const wrapper=Iterator.from(raw);
    const left=wrapper.next();
    const right=wrapper.return();
    const source={get [Symbol.iterator](){log.push('lookup');return function(){log.push('open');return raw;};}};
    const all=Iterator.concat([5],source,[8]);
    const before=log.slice();
    const values=all.toArray();
    class Count extends Iterator {
        constructor() {super();this.i=0;}
        next() { return {value:++this.i,done:this.i>3}; }
    }
    const n=new Count();
    return [wrapper===raw,wrapper instanceof Iterator,left,right,before,values,log,Iterator.from(n)===n,
        n.map(x=>x*x).toArray(),Object.prototype.toString.call(n)];
}

export function invalidIterators() {
    const events=[];
    const object=()=>({next:()=>({value:1,done:false}),return(){events.push('close');return {done:true};}});
    const checks=[()=>new Iterator(),()=>Iterator.from(3),()=>Iterator.concat(1),()=>[].values().reduce(()=>0),
        ()=>[1].values().take(-1),()=>[1].values().drop(NaN),()=>[1].values().chunks(0),
        ()=>[1].values().windows(1.5),()=>[1].values().windows(1,'bad'),
        ()=>[1].values().flatMap(()=> 's').toArray(),()=>Iterator.prototype.map.call(object(),5),
        ()=>Iterator.prototype.take.call(object(),-2),()=>Iterator.prototype.some.call(object(),null)];
    return [checks.map(f=>{try {f();return 'ok';}catch(e){return e.name;}}),events];
}

export function pairing() {
    const log=[];
    function* stream(key) {try {yield key;yield key+1;} finally {log.push(key);}}
    const first=Iterator.zip([stream(2),stream(4)]).take(1).toArray();
    const joined=Iterator.zip([[1,2],[3]],{mode:'longest',padding:[-1,-2]}).toArray();
    const keyed=Iterator.zipKeyed({a:[1],gone:undefined,b:[3,4]},
        {mode:'longest',padding:{a:9}}).toArray();
    const pair=Iterator.zip([[1],[2,3]],{mode:'strict'});
    const row=pair.next();
    try { pair.next(); } catch(e) {log.push(e.name);}
    const failed=[];
    for (const op of ['next','return','next']) {
        try { failed.push(pair[op]()); } catch (e) { failed.push(e.name); }
    }
    return [first,log,joined,keyed,Object.getPrototypeOf(keyed[0])===null,row,failed,
        Iterator.zip([[1,2],[4]]).toArray(),Iterator.zip([]).toArray(),
        Iterator.zipKeyed({}).toArray(),Iterator.zip([[3],[5]],{mode:'strict'}).toArray()];
}

export function iteratorRecords() {
    const log=[];
    function source(name) {
        return {
            [Symbol.iterator]() {log.push('open'+name);return this;},
            next(...args) {log.push(['next',name,...args]);return {done:false,value:name,extra:1};},
            return(...args) {log.push(['return',name,...args]);return {done:true,extra:2};}
        };
    }
    const records=Iterator.zip([source('x'),source('y')]);
    const head=records.next();
    const after=records.return();
    const empty=Iterator.zip([source('a'),source('b')]);
    empty.return();
    const wrapped=Iterator.from(source('s'));
    const a=wrapped.next(2);
    const b=wrapped.return(3);
    return [head,after,log,a,b];
}
