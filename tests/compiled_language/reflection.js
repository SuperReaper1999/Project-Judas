// 🛰 Unicode before the functions exercises UTF-16 to UTF-8 source spans.
export function functionText() {
    function times(value) { /* keep this comment */ return value*3; }
    const square=x=>x*x;
    const obj={
        'é':function add(a,b){return a+b;},
        get value() { return '☂'; },
        *values(){yield this.value;}
    };
    class Sample {
        constructor(id){this.id=id;}
        static make(id){return new Sample(id);}
        read() {return this.id;}
    }
    return [times,square,obj.é,obj.values,Object.getOwnPropertyDescriptor(obj,'value').get,
        Sample,Sample.make,Sample.prototype.read,Math.log,times.bind({})]
        .map(f=>[f.name,String(f),f.toString()===Function.prototype.toString.call(f)]);
}

export function functionOrigins() {
    function sample(a) {return a;}
    class Point {
        constructor(x) {this.x=x;}
        get value(){return this.x;}
        read() {return this.x;}
    }
    return [sample,Point,Point.prototype.read,Object.getOwnPropertyDescriptor(Point.prototype,'value').get,
        sample.bind(null),Math.abs].map(f=>[f.lineNumber,f.columnNumber,f.fileName?.endsWith('reflection.js')]);
}

export function functionProtocol() {
    class A {}
    class B extends A {
        static [Symbol.hasInstance](x){return x?.override===true;}
    }
    const b=new B(),bound=A.bind(null),ordinary=Function.prototype[Symbol.hasInstance];
    const log=[b instanceof A,b instanceof B,b instanceof bound,ordinary.call(B,b),
        ordinary.call(bound,b),ordinary.call({},{}),{override:true} instanceof B];
    for (const run of [()=>A.caller,()=>B.arguments,()=>{bound.caller=1;},
            ()=>Function.prototype.toString.call({}),()=>ordinary.call(()=>true,{})]) {
        try {run();log.push('ok');} catch(e) {log.push(e.name);}
    }
    const d=Object.getOwnPropertyDescriptor(Function.prototype,'caller');
    return [log,d.get===d.set,d.get===Object.getOwnPropertyDescriptor(Function.prototype,'arguments').get];
}
