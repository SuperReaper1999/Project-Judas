// Brands live on receivers, independently of the public prototype chain.
export function privateBrands() {
    const calls=[];
    class Base {
        ready=[#show in this,#x in this,#balance in this];
        #x=2;
        get #balance(){ return this.#x*2; }
        set #balance(v){ this.#x=v+1; }
        #show(){ return this.#balance; }
        method(o){ return o.#show; }
        test(o){ return [#x in o,#show in o,#balance in o]; }
        update(v){ this.#balance=v; return this.#show(); }
        read(o){ return o?.#x; }
        replace(){ this.#show=3; }
        static #field=4;
        static has(o){ return #field in o; }
        static read(){ return this.#field; }
    }
    class Derived extends Base {
        #x=19;
        compare(o){return [this.#x,super.read(o),#x in o];}
    }
    const a=new Base(), b=new Derived();
    const f=Object.create(a), p=new Proxy(a,{has(){calls.push("has");return true;},get(){calls.push("get");return 5;}});
    const errors=[];
    for(const run of [()=>a.method(f),()=>a.method(p),()=>a.read(f),()=>a.read(p),()=>a.replace(),
                       ()=>a.test(1),()=>Derived.read(),()=>a.method(b).call(f)]) {
        try {run();} catch(e) {errors.push(e.name);}
    }
    Object.freeze(a);
    return [a.ready,b.ready,a.test(b),a.test(p),a.test(f),a.test(Base.prototype),a.read(null),
        a.method(a)===b.method(b),a.method(a).name,a.update(6),b.compare(a),b.compare(b),
        Base.has(Base),Base.has(Derived),Base.read(),Reflect.ownKeys(a),calls,errors];
}

export function privateInitialization() {
    const log=[];
    class Factory { constructor(value){return value;} }
    class Stamp extends Factory {
        #token=(log.push("stamp"),38);
        static has(value){return #token in value;}
        static token(value){return value.#token;}
    }
    const frozen=Object.freeze({});
    try { new Stamp(frozen); } catch(e){ log.push(e.name); }
    // The proxy is its own private receiver even with a frozen target.
    const proxy=new Proxy(frozen,{});
    new Stamp(proxy);
    const obj={}, stamped=new Stamp(obj);
    try { new Stamp(stamped); } catch(e){ log.push(e.name); }
    class Only {
        #method(){return 9;}
        static has(value){return #method in value;}
        static call(value){return value.#method();}
    }
    const item=new Only();
    const make=()=>class {
        get #read(){return 7;}
        set #write(v){log.push(v);}
        has(o){return [#write in o,#read in o,o?.#read];}
        knows(o){return #write in o;}
        run(){
            this.#write=this.#read;
            try {this.#read=2;} catch(e){log.push(e.name);}
            try {return this.#write;} catch(e){log.push(e.name);}
        }
    };
    const A=make(), B=make(), a=new A(), b=new B();
    a.run();
    return [stamped===obj,Stamp.has(obj),Stamp.token(obj),Stamp.has(frozen),Stamp.has(proxy),Stamp.token(proxy),
        Only.has(item),Only.call(item),
        Only.has(Object.create(item)),a.has(a),b.knows(a),log];
}
