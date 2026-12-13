export function numericArguments() {
    const events=[];
    const marker=n=>({valueOf(){events.push(n);return n;}});
    const attempt=fn=>{try{return fn();}catch (e){return e.name;}};
    const ignored=[
        attempt(()=>Math.abs(-3,Symbol())),
        attempt(()=>Math.ceil(1.1,2n)),
        attempt(()=>Math.sqrt(4,marker(111))),
        attempt(()=>Math.pow(2,3,Symbol())),
        attempt(()=>Math.imul(4,marker(2),5n))
    ];
    const ordered=[
        attempt(()=>Math.max(NaN,1,Symbol())),
        attempt(()=>Math.min(0,NaN,3n)),
        attempt(()=>Math.max(marker(3),Symbol(),marker(5))),
        attempt(()=>Math.hypot(marker(4),1n,marker(6))),
        attempt(()=>Math.pow(Symbol(),marker(7))),
        attempt(()=>Number.isNaN(Math.max(NaN,marker(8)))),
        attempt(()=>Math.max("4",true,-3)),
        attempt(()=>Math.hypot(-7)),
        attempt(()=>Math.hypot()),
        attempt(()=>Math.hypot(-3,4)),
        attempt(()=>Object.is(Math.min(-0,0),-0)),
        attempt(()=>Object.is(Math.max(-0,0),0))
    ];
    return [ignored,ordered,events];
}
