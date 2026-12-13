export function factoryMethods() {
    const events=[],results=[];
    function attempt(key,cb){
        events.length=0;
        let v;
        try{
            const a=cb();
            v=[a.constructor.name,Array.isArray(a),a.length,Object.keys(a),a[0],a[1],a[2]];
        }catch(e){v=e.name;}
        results.push([key,[v,events.slice()]]);
    }
    class Bag {
        constructor(...args){events.push(['new',...args]);}
    }
    class Row extends Array {}
    class Capture {
        constructor(...args){
            events.push(['new', ...args]);
            return new Proxy({},{
                defineProperty(o,p,d){events.push(['define',p,d.value,d.enumerable]);return Reflect.defineProperty(o,p,d);},
                set(o,p,v){events.push(['put',p,v]);o[p]=v;return true;}
            });
        }
    }
    const iterable={
        get [Symbol.iterator]() {
            events.push('get');
            return function(){
                events.push('iterator');
                let i=0;
                return {
                    next(){events.push('next');return ++i<=2?{value:i}:{done:true};},
                    return(){events.push('return');return {done:true};}
                };
            };
        }
    };
    const like={
        get length(){events.push('length');return {valueOf(){events.push('count');return 2;}};},
        get 0(){events.push('read');return 'a';}
    };
    const mapper=function(v,i){events.push(['map',this?.x,v,i]);return String(v)+i;};
    const nonCtor=()=>{};
    const wrapped=new Proxy(Bag,{construct(t,a){events.push('construct');return Reflect.construct(t,a);}});
    const reject=new Proxy(Bag,{construct(){return Object.freeze({});}});
    for(const C of [undefined,null,Bag,Row,Capture,Array,Object,nonCtor,Math.max,wrapped,reject,Bag.bind(null,7),nonCtor.bind(null)]) {
        const label=(C?.name??String(C));
        attempt(label+':from',()=>Array.from.call(C,iterable,mapper,{x:2}));
        attempt(label+':fail',()=>Array.from.call(C,iterable,v=>{throw new RangeError();}));
        attempt(label+':like',()=>Array.from.call(C,like,mapper,{x:3}));
        attempt(label+':of',()=>Array.of.call(C,2,3,4));
    }
    return results;
}

export function factoryExceptions() {
    const out=[], log=[];
    function attempt(id,fn){
        log.length=0;
        let v;
        try{const x=fn();v=[x.constructor.name,x.length,Array.isArray(x),x[0],x[1]];}
        catch(e){v=e.name;}
        out.push([id,[v,log.slice()]]);
    }
    class Bag{constructor(...a){log.push(['new',...a]);}}
    class Row extends Array{}
    for(const C of [Array,Row,Bag]){
        const label=C.name;
        for(const obj of [null,undefined,3,'😄a',true,{}, {length:null},{length:2.1}, {length:1,[Symbol.iterator]:null},{[Symbol.iterator]:1}]){
            attempt(label+':value:'+String(obj),()=>Array.from.call(C,obj));
        }
        for(const step of ['get','iterator','next','done','value','map','ok']){
            let i=0;
            function phase(tag){ log.push(tag); if(step===tag) throw new RangeError(); }
            const source={
                get [Symbol.iterator](){phase('get');return function(){
                    phase('iterator');return {
                        next(){
                            phase('next');return {
                                get done(){phase('done');return i++>0;},
                                get value(){phase('value');return 2;}
                            };
                        },
                        return(){log.push('close');throw new SyntaxError();}
                    };
                };}
            };
            attempt(label+':step:'+step,()=>Array.from.call(C,source,v=>{phase('map');return 2*v;}));
        }
        attempt(label+':length',()=>Array.from.call(C,{get length(){log.push('length');return 2;},get 1(){log.push('read');return 7;}}));
        attempt(label+':undefined',()=>Array.of.call(C,undefined));
    }
    return out;
}

export function newTargets(){
  const results=[];
  function inspect(name,fn){
     if(typeof fn!=='function'){results.push([name,'absent']);return;}
     function accepts(value){
        try{ Reflect.construct(function(){},[],value); return true; }catch(e){return e.name;}
     }
     results.push([name,[accepts(fn),accepts(fn.bind(null)),accepts(new Proxy(fn,{}))]]);
  }
  const builtins={
    Array,Number,String,Object,Boolean,Date,BigInt,Symbol,Proxy,RegExp,
    Iterator,WeakMap,WeakSet,WeakRef,Set,Map,Error,TypeError,URIError,InternalError,RangeError,
    SuppressedError,SyntaxError,AggregateError,EvalError,ReferenceError,DOMException,DisposableStack,
    Uint8Array,ArrayBuffer,SharedArrayBuffer,DataView,parseInt,isFinite,escape,encodeURI
  };
  for (const key of Object.keys(builtins)) inspect(key,builtins[key]);
  inspect('Math.min',Math.min);inspect('Array.of',Array.of);inspect('Array.from',Array.from);
  inspect('TypedArray',Object.getPrototypeOf(Int32Array));
  inspect('method',({a(){}}).a);
  inspect('arrow',()=>{});
  inspect('function',function hello(){});
  inspect('class',class {});
  inspect('generator',function*(){});
  inspect('empty',Object.getPrototypeOf(function(){}));
  const revised=Math.sin;
  try { revised.prototype={}; inspect('modified',revised); }
  finally { delete revised.prototype; }
  let entered=false;
  try{ new (new Proxy(()=>{}, {construct(){entered=true;return {};}}))(); }catch(e){}
  results.push(['proxy',[entered]]);
  return results;
}
