export function namedErrors() {
    class RouteError extends Error {
        constructor(message,options) {super(message,options);this.id=42;}
    }
    const options=Object.create({cause:{id:5}});
    const e=new RouteError('missing',options);
    const base=Error();
    const typed=TypeError('bad');
    const first=[String(e),e.id,e.name,e.cause.id,
        e instanceof RouteError,e instanceof Error,Error.isError(e),Object.prototype.toString.call(e),
        Object.keys(e),Object.getOwnPropertyNames(e),Object.getOwnPropertyNames(base),
        Object.hasOwn(typed,'name'),String(typed),Error.isError(Object.create(Error.prototype))];
    e.name='MissingRoute';
    const stack=typeof e.stack;
    e.stack='custom';
    return [first,stack,e.stack,String(e),Object.keys(e),Error.prototype.toString.call({message:'plain'}),
        Error.prototype.toString.call({name:'',message:123}),String(new RangeError())];
}

export function causalErrors() {
    const thrown=new Error('inner');
    const a=new AggregateError(new Set([thrown,3]),'failed',{cause:9});
    const s=SuppressedError(a,'previous','combined',{cause:null});
    const reasons=[()=>AggregateError(1),()=>new Error(Symbol('no')),()=>Error.prototype.toString.call(undefined)];
    return [a.name,a.message,a.cause,a.errors.length,a.errors[0]===thrown,a.errors[1],
        s.name,s.message,s.error===a,s.suppressed,s.cause,Object.keys(s),Object.getOwnPropertyNames(s),
        a instanceof Error,s instanceof SuppressedError,Error.isError(s),
        reasons.map(fn=>{try {fn();} catch (e) {return e.name;}})];
}

export function callSites() {
    const old=Error.stackTraceLimit,prepare=Error.prepareStackTrace;
    function make() {return new TypeError('example');}
    try {
        Error.stackTraceLimit=1;
        const obj={};
        Error.captureStackTrace(obj);
        const initial=[typeof obj.stack,Error.isError(obj),Object.keys(obj),
            Object.getOwnPropertyNames(obj),Error.stackTraceLimit];
        Error.prepareStackTrace=(error,frames)=>{
            const frame=frames[0];
            return [error.name,frames.length,frame.getFunctionName(),frame.isConstructor(),
                typeof frame.getFileName(),frame.getLineNumber()>0,frame.getColumnNumber()>0,
                frame.isNative(),Object.prototype.toString.call(frame)];
        };
        const formatted=make().stack;
        return [initial,formatted];
    } finally {
        Error.stackTraceLimit=old;
        Error.prepareStackTrace=prepare;
    }
}

export function domErrors() {
    const p=new DOMException('disconnected','NetworkError');
    const q=new DOMException();
    return [p.name,p.message,p.code,DOMException.NETWORK_ERR,q.name,q.message,q.code,
        p instanceof DOMException,p instanceof Error,Error.isError(p),
        String(p),Object.prototype.toString.call(p),typeof p.stack,
        Object.keys(p),Object.keys(DOMException).length,p.DATA_CLONE_ERR,
        new DOMException('old','ValidationError').code,new DOMException('a','AbortError').code];
}
