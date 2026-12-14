// Hold targets until unregister. Collection timing is deliberately unspecified.
export function registrations() {
    const events=[];
    const registry=new FinalizationRegistry(x=>events.push(x));
    const token={}, first={}, second=Symbol('target'), other=Symbol('token');
    events.push(Object.prototype.toString.call(registry),Object.keys(registry));
    events.push(registry.register(first,'one',token),registry.register(first,'two',token));
    registry.register(second,3,other);
    events.push(registry.unregister({}),registry.unregister(token),registry.unregister(token),
        registry.unregister(other),typeof first,typeof second);
    return events;
}

export function validation() {
    const events=[];
    class Registry extends FinalizationRegistry {}
    const r=new Registry(()=>{}), target={}, global=Symbol.for('shared');
    for (const bad of [()=>FinalizationRegistry(()=>{}),()=>new FinalizationRegistry(1),
        ()=>r.register(null,1),()=>r.register(1,2),()=>r.register(global,1),
        ()=>r.register(target,target),()=>r.register(target,1,null),
        ()=>r.register(target,1,global),()=>r.unregister(null),()=>r.unregister(global),
        ()=>r.unregister.call({},target),()=>r.register.call({},target,0)]) {
        try { bad(); events.push('accepted'); } catch (error) { events.push(error.name); }
    }
    events.push(r instanceof Registry,r instanceof FinalizationRegistry);
    return events;
}
