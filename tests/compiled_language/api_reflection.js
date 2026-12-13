import {Entity,UtilityAgent,world} from "judas";

export function engineWrapperText() {
    const text=fn=>Function.prototype.toString.call(fn);
    const entity=text(Entity);
    const agent=text(UtilityAgent);
    const valid=Object.getOwnPropertyDescriptor(Entity.prototype,"valid");
    return [entity.startsWith("class Entity "),agent.startsWith("class UtilityAgent "),
        entity.length,agent.length,text(Entity.prototype.hasTag),text(valid.get),
        world.hasOwnProperty('readCharacterMotion'),text(Entity.bind(null)).includes("[native code]")];
}
