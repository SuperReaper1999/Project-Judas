export function halfPrecision() {
    const mid=1+2**-11;
    const values=[-0,0,1,1.5,-1.25,65504,65519,65520,Infinity,-Infinity,NaN,
        2**-25,3*2**-25,2**-24,2**-14,2**-14-2**-25,2**-24-2**-26,
        mid-Number.EPSILON,mid,mid+Number.EPSILON,1+3*2**-11];
    const half=Float16Array.from(values);
    const words=new Uint16Array(half.buffer);
    const view=new DataView(new ArrayBuffer(5));
    const encode=x=>Object.is(x,-0)?'-0':String(x);
    const results=values.map((x,i)=>{
        view.setFloat16(1,x,true);
        view.setFloat16(3,x);
        return [encode(Math.f16round(x)),encode(half[i]),encode(view.getFloat16(1,true)),
            encode(view.getFloat16(3)),!Number.isNaN(x)&&words[i],view.getUint8(4)===view.getUint8(1)];
    });
    return [Float16Array.BYTES_PER_ELEMENT,half.byteLength,results,
        [...Float16Array.of(5,-4.5,0.25).toSorted()]];
}

export function powerText() {
    const probes=[-1074,-1017,-44,-24,-22,0,8,53,89,149,956,1023];
    return probes.map(exponent=>{
        const x=2**exponent;
        return [String(x),String(-x),JSON.stringify(x),Number(String(x))===x];
    });
}

export function preciseSums() {
    const max=Number.MAX_VALUE, min=Number.MIN_VALUE, half=2**-53;
    const samples=[[],[-0,-0],[-0,0],[-1,1],[min,min,-min],
        [1,half],[1,half,min],[1,half,-min],[1,3*half],[-1,-half,-min],
        [1e28,1,-1e28], [max,max,-max], [max,max], [max, max, -max, min, -max],
        [Infinity,1],[-Infinity,Infinity],[NaN,-Infinity],new Float64Array([320,4.5,-318])];
    return samples.map(xs=>{
        const sum=Math.sumPrecise(xs);
        return Object.is(sum,-0)?'-0':String(sum);
    });
}

export function preciseProtocol() {
    const log=[];
    function* items() {
        try {
            yield Infinity;
            yield NaN;
            yield '4';
            yield 1;
        } finally {log.push('closed');}
    }
    function* numbers(){yield 2;yield 1.5;yield -3;}
    for (const input of [null,3,[3n],items(),new Set([2,1]),numbers()]) {
        try { log.push(Math.sumPrecise(input)); }
        catch (e) { log.push(e.name); }
    }
    const sum=Math.sumPrecise;
    try {sum();} catch(e) {log.push(e.name);}
    return log;
}
