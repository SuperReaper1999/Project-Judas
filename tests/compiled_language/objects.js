export function descriptors() {
    const result = [];
    const base = {
        get total() { return this.level * 5; },
        set total(value) { this.level = value / 5; },
        kind: 'base'
    };
    const obj = Object.create(base, {
        level: { value: 2, enumerable: true, writable: true },
        id: { value: 7 }
    });
    result.push(obj.total, obj.kind, Object.getPrototypeOf(obj) === base, base.isPrototypeOf(obj));
    obj.total = 45;
    Object.defineProperty(obj, 'level', {value: 10});
    const d = Object.getOwnPropertyDescriptors(obj);
    result.push(obj.total, d.level.value, d.level.enumerable, d.level.writable, d.level.configurable,
        Object.keys(obj), Object.getOwnPropertyNames(obj), obj.propertyIsEnumerable('id'),
        Object.hasOwn(obj, 'level'), 'kind' in obj, Object.hasOwn(obj, 'total'));
    try { obj.id = 9; } catch (e) { result.push(e.name); }
    try { delete obj.level; } catch (e) { result.push(e.name); }
    try { Object.defineProperty(obj,'id',{writable:true}); } catch (e) { result.push(e.name); }
    return [result, obj.id, Object.getOwnPropertyDescriptor(base,'total').get.call(obj)];
}

export function dictionaries() {
    const dict = Object.create(null);
    dict.toString = 'text';
    dict.__proto__ = 7;
    const keys = Object.keys(dict);
    const detached = Object.getPrototypeOf(dict) === null;
    const proto = {inherited:4};
    Object.setPrototypeOf(dict,proto);
    let cycle;
    try { Object.setPrototypeOf(proto,dict); } catch (e) { cycle = e.name; }
    const entries = Object.fromEntries([['one','A'], {0:'two',1:'B'}]);
    return [keys, detached, dict.inherited, dict.__proto__, Object.hasOwn(dict,'__proto__'),
        cycle, Object.prototype.hasOwnProperty.call(dict,'toString'), entries];
}

export function integrity() {
    const obj = {a:5}, log = [];
    Object.preventExtensions(obj);
    log.push(Object.isExtensible(obj), Object.isSealed(obj), Object.isFrozen(obj));
    try { obj.b = 7; } catch (e) { log.push(e.name); }
    obj.a++;
    Object.seal(obj);
    log.push(obj.a, Object.isSealed(obj), Object.isFrozen(obj));
    obj.a++;
    try { delete obj.a; } catch (e) { log.push(e.name); }
    let count = 0;
    const accessor = Object.freeze({set value(v) { count += v; }});
    accessor.value = 5;
    Object.freeze(obj);
    try { obj.a = 30; } catch (e) { log.push(e.name); }
    return [log, obj.a, count, Object.isFrozen(obj), Object.isFrozen(4)];
}

export function reflect() {
    const proto = {get value() { return this.x; }, set value(v) { this.x = v; }};
    const obj = {x:2};
    const before = Reflect.get(proto,'value',obj);
    const assigned = Reflect.set(proto,'value',42,obj);
    const defined = Reflect.defineProperty(obj,'private',{value:4});
    const overwritten = Reflect.defineProperty(obj,'private',{value:5});
    return [before, assigned, obj.x, defined, overwritten, Reflect.has(obj,'private'), Reflect.ownKeys(obj),
        Reflect.set(obj,'private',8), Reflect.deleteProperty(obj,'private'),
        Reflect.getOwnPropertyDescriptor(obj,'private').value, Reflect.deleteProperty(obj,'x'),
        Reflect.preventExtensions(obj), Reflect.set(obj,'x',3), Reflect.isExtensible(obj)];
}

export function indexedProperties() {
    const values = [1,2,3];
    let backing = 4;
    Object.defineProperty(values,1,{get() {return backing;},set(v){backing=v;},enumerable:false});
    const a = values.map(x => x * 2);
    values[1] = 20;
    const b = [...values];
    Object.defineProperty(values,2,{configurable:false});
    let reason;
    try { values.length = 1; } catch (e) { reason=e.name; }
    return [Object.keys(values), Object.getOwnPropertyNames(values), a, b, reason, values.length,
        values, values.reduce((x,y)=>x+y), Object.getOwnPropertyDescriptor(values,1).enumerable];
}

export function borrowedMethods() {
    const list = {0:'first',2:'last',length:3};
    const a = Array.prototype.map.call(list, (item,i,parent) => [item, i, parent === list]);
    const dropped = Array.prototype.splice.call(list,1,1,'new','yes');
    const count = Array.prototype.push.call(list,'done');
    Array.prototype.reverse.call(list);
    const b = Array.prototype.slice.call(list,1,3);
    const c = Array.prototype.slice.call('test',1,-1);
    const frozen = Object.freeze([1,2]);
    let reason;
    try { frozen.shift(); } catch (e) { reason=e.name; }
    return [a,dropped,Object.keys(dropped),count,list,b,c,reason];
}

export function redefinition() {
    function Example() {}
    Example.prototype = {value:42};
    const e = new Example();
    const dict = {__proto__:null, answer:42};
    let applied = false;
    try {
        Object.defineProperties(dict,{valid:{value:1},invalid:{value:2,get(){return 88;}}});
    } catch (e) { applied = Object.hasOwn(dict,'valid'); }
    let got;
    const target = {set test(v) { throw new RangeError('setter '+v); }};
    try { Reflect.set(target,'test',1); } catch (e) {got=e.name;}
    return [e.value, e instanceof Example, Object.getPrototypeOf(dict)===null, typeof dict.toString, applied, got];
}

export function fromEntriesReadOrder() {
    const log=[];
    const take=fn=>{try{return fn();}catch(e){return e.name??e;}};
    function pair(mode) {
        const key={toString(){log.push('key');if(mode==='key')throw 11;return 'slot';}};
        return {get 0(){log.push('read 0'); return key;},get 1(){log.push('read 1');if(mode==='value')throw 12;return 23;}};
    }
    function iterable(mode) {
        return {[Symbol.iterator](){let done=false;return {
            next(){if(done)return {done:true};done=true;return {done:false,value:pair(mode)};},
            return(){log.push('close');return {done:true};}
        };}};
    }
    return ['normal','value','key'].map(mode=>{
        log.length=0;
        const result=take(()=>Object.fromEntries(iterable(mode)).slot);
        return [result,log.slice()];
    });
}

export function enumerableKeyBeforeReceiver() {
    const log=[];
    const take=fn=>{try{return fn();}catch(e){return e.name??e;}};
    const key={toString(){log.push('key');return '0';}};
    const throwKey={toString(){log.push('throw');throw 17;}};
    const query=Object.prototype.propertyIsEnumerable;
    return [take(()=>query.call(null,key)),take(()=>query.call(undefined,throwKey)),
        query.call('x','0'),query.call('x','length'),query.call(Object('x'),key),log];
}

export function objectOnlyChecks() {
    const log=[];
    const key={toString(){log.push('key');return 'length';}};
    const take=fn=>{try{return fn();}catch(e){return e.name;}};
    return [take(()=>key in 'x'),take(()=>Reflect.has('x',key)),
        take(()=>Reflect.get('x','length')),take(()=>Reflect.has(1n,'valueOf')),
        take(()=>Object.create('x')),'length' in Object('x'),
        Reflect.has(Object('x'),'0'),Object.hasOwn('x','length'),
        Object.getPrototypeOf(Object.create(null))===null,log];
}
