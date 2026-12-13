function value(label, log, number) {
    return {
        get valueOf() {
            log.push('get:'+label);
            return function() { log.push('call:'+label); return number; };
        },
        toString() { log.push('text:'+label); return label; }
    };
}

export function conversionOrder() {
    const log = [];
    const a = value('A',log,12);
    const b = value('B',log,30);
    const result = [a+b, a<b, a-b, a+':', 'tag'+b, a==12, 42==a, a==b, a===a,
                    String(a), Number(b), +a, Math.abs(b), `${a}`, {[b]:4}];
    return [result,log];
}

export function exotic() {
    const calls = [];
    const key = Symbol('key');
    const object = {
        [Symbol.toPrimitive](hint) {
            calls.push(hint);
            return hint==='number' ? 8 : hint==='string' ? key : 12n;
        }
    };
    const record = {[object]:9};
    let failed;
    try { String(object); } catch (e) { failed=e.name; }
    return [object*2, Number(object), String(object+5n), object==12n,
            record[key],record[object],object in record,failed,calls];
}

export function invalidConversion() {
    const errors = [];
    for(const x of [
        Object.create(null),{toString(){return {};},valueOf(){return this;}},
        {[Symbol.toPrimitive]:5}, {[Symbol.toPrimitive](){return {};}},
        {get valueOf(){throw new RangeError('bad');}}
    ]) {
        try { +x; } catch(e) { errors.push(e.name); }
    }
    return errors;
}

export function boxed() {
    const a = new Number(13), b = new String('ice'), c = Object(false), d = Object(5n);
    const k = Symbol('coal'), s = Object(k);
    const list = [a,b,c,d,s];
    return [list.map(x=>typeof x), list.map(x=>typeof x.valueOf()), list.map(x=>Object.prototype.toString.call(x)),
        +a, a.toFixed(2), b.length,b[1],b.toUpperCase(),[...b],Object.keys(b),
        c.valueOf(),!!c,String(d),s.valueOf()===k,s.toString(),s==k,
        JSON.stringify([a,b,c]),Object.getPrototypeOf(7)===Number.prototype,
        a instanceof Number,b instanceof String,c instanceof Boolean];
}

export function implicitKeyOrder() {
    const trace=[];
    const key={[Symbol.toPrimitive](hint){trace.push(hint);return 'a';}};
    const obj={a:3};
    obj[key]+= (trace.push('increment'),4);
    const old=obj[key]++;
    const value=(obj[key]=(trace.push('replace'),9));
    return [old,value,trace,delete obj[key],Object.keys(obj)];
}

export function symbolsAndConversion() {
    const pair={length:3,0:'left',2:'right',[Symbol.isConcatSpreadable]:true};
    const item=['a','b'];
    item[Symbol.isConcatSpreadable]=false;
    const a=[1].concat(pair,item);
    const isEven={[Symbol.hasInstance](n){return n%2===0;}};
    const boxed=Object.assign(7,{other:3});
    const array=[1,2];
    array.join=()=> 'custom';
    return [a,2 in a,a[4]===item,4 instanceof isEven,7 instanceof isEven,
            typeof boxed,+boxed,boxed.other,String(array)];
}
