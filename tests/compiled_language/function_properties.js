export function boundMetadata(){
    const results=[], log=[];
    function logCase(id,fn){
        log.length=0;
        let out;
        try { out=fn(); }catch(e){out=e.name;}
        results.push([id,[out,log.slice()]]);
    }
    function fields(f){
        return [f.name, String(f.length), Object.getOwnPropertyNames(f),Object.hasOwn(f,'name'),Object.hasOwn(f,'length')];
    }
    function combo(f){
        const b=Function.prototype.bind.call(f,null,1);
        return fields(b);
    }
    for(const x of [1,2.6,-1,Infinity,NaN,null,undefined,'3',true,{},Symbol()] ){
        logCase('value:'+String(x),()=>{
            function f(a,b,c){}
            Object.defineProperty(f,'name',{get(){log.push('name');return x;}, configurable:true});
            Object.defineProperty(f,'length',{get(){log.push('length');return x;},configurable:true});
            return combo(f);
        });
    }
    logCase('proxy',()=>{
        const f=new Proxy(function ping(a,b,c){}, {
            getOwnPropertyDescriptor(t,k){log.push('desc:'+k);return Object.getOwnPropertyDescriptor(t,k);},
            get(t,k){log.push('get:'+k);return t[k];}
        });
        return combo(f);
    });
    logCase('deleted',()=>{
        function f(a,b,c){}
        const before=fields(f);
        const n=Reflect.deleteProperty(f,'name'),l=Reflect.deleteProperty(f,'length');
        return [before,n,l,fields(f),combo(f)];
    });
    logCase('inherited',()=>{
        function f(a,b,c){}
        Object.setPrototypeOf(f,{name:'parent',length:17});
        delete f.name; delete f.length;
        return [fields(f),combo(f)];
    });
    logCase('null',()=>{
        const f=Object.setPrototypeOf((a,b)=>a+b,null);
        return combo(f);
    });
    logCase('revised',()=>{
        class Demo{static foo(){}}
        Object.defineProperty(Demo,'name',{value:'Changed'});
        Object.defineProperty(Demo,'length',{value:Infinity});
        return [fields(Demo),combo(Demo)];
    });
    logCase('revoke',()=>{
        const c=Proxy.revocable(()=>{},{});
        c.revoke();
        return Function.prototype.bind.call(c.proxy,null).name;
    });
    return results;
}

export function propertyOrder(){
    const out=[];
    function fn(x,y){}
    const arrow=()=>{};
    class Row{static named(){}}
    class Custom{static x=5;static name='override';static length=22;}
    const generator=function*(){};
    let count=0;
    function observe(f) {
        let desc=Object.getOwnPropertyDescriptors(f), keys=Reflect.ownKeys(f);
        out.push([count++,[keys.map(String),keys.map(k=>[desc[k].configurable,desc[k].enumerable,desc[k].writable]),
            Reflect.has(f,'length'),f.name,f.length]]);
    }
    for(const x of [fn,Row,Custom,arrow,generator,arrow.bind(null),Function.prototype,Function.prototype.constructor,Math.sin,new Proxy(fn,{})])observe(x);
    fn.prop=true; Object.defineProperty(fn,'length',{value:1});observe(fn);
    delete fn.length;Object.defineProperty(fn,'length',{value:17});observe(fn);
    return out;
}

export function metadataEdits() {
    const out=[];
    function observe(f) {
        const values=[];
        for(const k in f) values.push(k);
        out.push([Object.keys(f),values,Object.getOwnPropertyNames(f)]);
    }
    function f(a,b){}
    Object.setPrototypeOf(f,{name:2,prototype:1,length:4,extra:17});
    observe(f);
    delete f.name;
    observe(f);
    Object.defineProperty(f,'length',{enumerable:true,value:17});
    f.field=true;
    observe(f);
    f.name='again';
    observe(f);
    Object.freeze(f);
    return [out,Reflect.deleteProperty(f,'name'),Reflect.deleteProperty(f,'length'),
        Reflect.set(f,'prototype',{}),Object.getOwnPropertyDescriptor(f,'prototype')];
}

export function generatorPrototypes(){
    const results=[],proto=x=>Object.getPrototypeOf(x);
    function check(label, fn) {
        let v;
        try{v=fn();} catch(e){v=e.name;}
        results.push([label,v]);
    }
    function *gen(x=1) {yield x;return x+1;}
    const oth=function* other(){};
    const source={*steps(){yield this.n;},n:8};
    const {steps}=source;
    const f=gen(4);
    const chain=x=>Reflect.ownKeys(x).map(key=>{
        const d=Object.getOwnPropertyDescriptor(x,key);
        return [String(key),typeof d.value,d.writable,d.configurable,d.enumerable];
    });
    check('own',()=>chain(gen));
    check('gen-proto',()=>chain(gen.prototype));
    check('family',()=>chain(proto(gen)));
    check('family-constructor',()=>[proto(gen).constructor.name,proto(gen).constructor.length,typeof proto(gen),
        proto(proto(gen).constructor)===Function.prototype.constructor,typeof proto(gen).constructor]);
    check('common',()=>chain(proto(gen.prototype)));
    check('parents',()=>[proto(gen.prototype)===proto(oth.prototype),proto(gen.prototype)===proto(steps.prototype),
        proto(proto(gen.prototype))===Iterator.prototype,proto(proto(gen))===Function.prototype,
        proto(gen).prototype===proto(gen.prototype),gen.prototype.constructor===proto(gen),gen.prototype!==oth.prototype,
        proto(f)===gen.prototype,gen.prototype.constructor===gen]);
    check('instances',()=>[f instanceof gen,f instanceof oth,source.steps() instanceof steps,steps() instanceof gen,
        f instanceof Iterator,gen instanceof proto(gen).constructor,gen instanceof Function.prototype.constructor]);
    check('tags',()=>[gen,proto(gen),gen.prototype,f,steps].map(v=>Object.prototype.toString.call(v)));
    check('method',()=>[chain(steps),steps.name,steps.length,source.steps().next()]);
    check('inherited',()=>{gen.prototype.x=7;return [f.x,gen().x,oth().x,f.next()];});
    check('bound',()=>{const b=gen.bind(null,5);return [b().next(),b() instanceof b];});
    check('replaced',()=>{const old=gen.prototype;gen.prototype={key:true};
        const v=gen();return [proto(v)===gen.prototype,proto(f)===old,v.key,typeof v.next,old.next.call(v)];});
    check('fallback',()=>{gen.prototype=4;const v=gen();return [proto(v)===proto(oth.prototype),v.next()];});
    return results;
}

export function nestedGeneratorProperties() {
    function* outer() {
        function* child(x){yield x;}
        const returned=function* (q){yield q+1;};
        yield [child,returned];
    }
    const [first,second]=outer().next().value;
    return [first,second].map(f=>{
        const it=f(11);
        let name;
        try { new f(1); } catch(e) {name=e.name;}
        return [typeof f.prototype,Object.getPrototypeOf(it)===f.prototype,
            it instanceof f,it.next().value,name];
    });
}

export function constructionOrder() {
    const log=[];
    function Body(...values) {
        this.args=values;
        this.target=new.target===Body?'body':'wrapper';
    }
    const first=Body.bind(null,1);
    const second=first.bind(null).bind(null,2);
    const a=new second(3,4);
    Body.prototype={kind:'later'};
    const b=new second(5);
    const args=[6,7];
    const other=Body.bind(null);
    Object.defineProperty(other,'prototype',{get(){
        log.push('prototype');
        args[0]=42;
        return {kind:'getter'};
    }});
    const c=Reflect.construct(Body,args,other);
    const wrapper=new Proxy(Body,{
        get(t,k,r){log.push(k);return Reflect.get(t,k,r);},
        construct(t,values,target){
            log.push(values.slice(),target===wrapper);
            return Reflect.construct(t,values,target);
        }
    });
    const d=new (wrapper.bind(null,8))(9);
    return [[a,b,c,d].map(o=>[o.args,o.kind,o.target]),log,args];
}


// QuickJS's bound wrapper uses the ordinary Function prototype. ECMAScript
// snapshots the target's actual prototype before reading length or name.
export function boundTargetPrototype() {
    const bind=Function.prototype.bind;
    const proto={marker:9};
    function target(a,b) { return [this.x,a,b]; }
    Object.setPrototypeOf(target,proto);
    const bound=bind.call(target,{x:2},3);
    Object.setPrototypeOf(target,null);
    const bare=bind.call(target,{x:7},8);
    function* generator() { yield 4; }
    const generatorBound=generator.bind(null);

    const log=[];
    const proxy=new Proxy(function sample(x) {return x;},{
        getPrototypeOf(){log.push('prototype');return proto;},
        getOwnPropertyDescriptor(t,k){log.push('own:'+k);return Reflect.getOwnPropertyDescriptor(t,k);},
        get(t,k,r){log.push('get:'+k);return Reflect.get(t,k,r);}
    });
    const wrapped=bind.call(proxy,null);
    const throwing=new Proxy(function () {},{
        getPrototypeOf(){log.push('throw prototype');throw 17;},
        get(t,k,r){log.push('unexpected '+k);return Reflect.get(t,k,r);}
    });
    let failure='no throw';
    try { bind.call(throwing,null); } catch (value) { failure=value; }
    return [Object.getPrototypeOf(bound)===proto,bound.marker,bound(4),bound.length,
        Object.getPrototypeOf(bare)===null,bare(6),
        Object.getPrototypeOf(generatorBound)===Object.getPrototypeOf(generator),
        generatorBound().next().value,
        Object.getPrototypeOf(wrapped)===proto,wrapped(5),wrapped.name,wrapped.length,failure,log];
}
