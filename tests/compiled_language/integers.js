export function wide() {
    const a=0xffff_ffff_ffff_ffffn, b=2n**119n+57n;
    let value=a;
    const record={id:b};
    const snapshots=[value++,++value,record.id--,--record.id];
    return [a+b,b-a,a*b,b/a,-b/a,b/-a,-b%a,b%(-a),a&b,a|b,a^(-b),~a,
        -a>>17n,-b<<21n,a<<(-4n), -1n>>800n, b**3n, ...snapshots].map(String);
}

export function widths() {
    const value=BigInt('0x8000000000000001');
    const bits=[0,1,7,32,63,64,65,88];
    const unsigned=new BigUint64Array([value,-1n,2n**90n+17n,BigInt('0b101')]);
    const signed=new BigInt64Array(unsigned.buffer);
    return [bits.map(n=>[String(BigInt.asUintN(n,-value)),String(BigInt.asIntN(n,value))]),
        Array.from(unsigned,String),Array.from(signed,String),value.toString(16),value.toString(32),
        String(BigInt(' -0082 ')),String(BigInt('0o77')),String(BigInt(1e21)),Number(33n),typeof value];
}

export function compareIntegers() {
    const huge=9007199254740993n, next=huge-1n;
    const errors=[];
    for (const fn of [()=>huge+2,()=>1n/0n,()=>2n**-1n,()=>3n>>>1n,
        ()=>+huge,()=>BigInt(1.1),()=>BigInt('3.14'),()=>BigInt(null),
        ()=>Math.floor(3n),()=>JSON.stringify([4n]),()=>BigInt.asIntN(-1,1n)]) {
        try { fn(); } catch(e) { errors.push(e.name); }
    }
    return [huge > Number(huge), huge != Number(huge), next == Number(huge),
        2n < 2.5, -2n > -2.5, -55n < -3n, -10n == '-10', 5n == '0b101',
        0n == null, 1n === 1, 1n == true, ''+huge, typeof -huge, errors];
}

export function arithmeticSweep() {
    let state=13n, check=0n;
    const mask=(1n<<122n)-1n;
    for (let i=1n;i<65n;i++) {
        const a=(state<<17n)-i**7n;
        const b=32771n-i**3n;
        state=((state*639809n+16807n)^(a>>5n))&mask;
        check=(check+(a/b)*(b|1n)-(a%b)+(state^(-i)))&mask;
    }
    return [state.toString(16), check.toString(10)];
}
