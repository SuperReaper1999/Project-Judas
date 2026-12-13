export function updates() {
    const events=[];
    class A {
        #score=2;
        get score(){ events.push("get");return this.#score; }
        set score(x){ events.push(x);this.#score=x; }
        static get id(){ return this.n; }
        static set id(v){ this.n=v; }
    }
    class B extends A {
        static n=7;
        static bump(){ return ++super.id; }
        change(B) {
            const key={toString(){events.push("key");return "score";}};
            const old=super.score++;
            const next=super[key]+=B;
            super.score??=0;
            [super.score]=[super.score+1];
            ({value:super.score}={value:super.score*2});
            return [old,next,()=>++super.score];
        }
    }
    const b=new B();
    const [old,next,add]=b.change(4);
    return [old,next,add(),b.score,B.bump(),B.n,A.n,events];
}

export function homes() {
    const results=[];
    const base={get x(){return this.count;},set x(v){this.count=v;}};
    const make=n=>({__proto__:base,count:n,move(v){return super.x+=v;}});
    const first=make(4),second=make(9);
    results.push(first.move(2),second.move.call(first,3),second.count);
    Object.setPrototypeOf(first,{get x(){return this.count*3;},set x(v){this.count=v/3;}});
    results.push(first.move(6),first.count,second.move(1));
    class Example {
        change(){ return super.x+=5; }
    }
    Object.setPrototypeOf(Example.prototype,base);
    const target={count:1};
    results.push(Example.prototype.change.call(target),target.count);
    Object.setPrototypeOf(Example.prototype,{get x(){return 42;}});
    try { Example.prototype.change.call(target); } catch(e) { results.push(e.name); }
    return results;
}

export function proxyReceiver() {
    const events=[];
    const value={n:5};
    const log=new Proxy({},{
        get(t,k,r){events.push([k,r===value]);return r.n;},
        set(t,k,v,r){events.push([k,r===value,v]);r.n=v;return true;}
    });
    class Parent {}
    class Child extends Parent { change(){super.n+=2;return super.n++;} }
    Object.setPrototypeOf(Child.prototype,log);
    return [Child.prototype.change.call(value),value.n,events];
}
