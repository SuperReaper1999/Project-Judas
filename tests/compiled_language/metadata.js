export function signatures() {
    const functions=[Array.from,Number.parseInt,Math.imul,Map.prototype.get,Array.prototype.values,
        String.prototype[Symbol.iterator],Symbol.prototype[Symbol.toPrimitive], Date.UTC,
        Object.defineProperty,JSON.stringify.bind(null,{}),Reflect.apply,Map,Int32Array,
        DataView.prototype.getFloat32, DataView.prototype.setFloat64, WeakMap.prototype.has];
    return functions.map(fn=>[fn.name,fn.length,typeof fn]);
}

export function intrinsicFlags() {
    const flags=(object,key)=>{
        const d=Object.getOwnPropertyDescriptor(object,key);
        return [d.enumerable,d.configurable,d.writable,typeof d.get,typeof d.set];
    };
    const symbol=Symbol('test'),boxed=Object(symbol);
    const x=new Uint16Array(2);
    return [flags(Uint16Array,'BYTES_PER_ELEMENT'),flags(Uint16Array.prototype,'BYTES_PER_ELEMENT'),
        flags(Symbol.prototype,'description'),flags(WeakRef.prototype,Symbol.toStringTag),
        flags(Symbol.prototype,Symbol.toPrimitive),flags(Math,Symbol.toStringTag),
        Reflect.set(Uint16Array,'BYTES_PER_ELEMENT',99),Reflect.set(x,'BYTES_PER_ELEMENT',99),
        symbol.description,boxed.description,Uint16Array.BYTES_PER_ELEMENT,x.BYTES_PER_ELEMENT,
        [JSON,Math,Reflect,boxed,Object(2n)].map(v=>Object.prototype.toString.call(v))];
}
