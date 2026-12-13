import {world} from "judas";

// Zero is a hole in a motion batch, so this probe needs no live motor.
export function motionViews() {
    const ids=new BigUint64Array(1), rows=new Float64Array(6).fill(41);
    const sharedIDs=new BigUint64Array(new SharedArrayBuffer(8));
    const sharedRows=new Float64Array(new SharedArrayBuffer(48)).fill(17);
    function read(a,b) {
        try { world.readCharacterMotion(a,b);return "ok"; }
        catch (error) { return error.name; }
    }
    return [read(ids,rows),read(sharedIDs,rows),read(ids,sharedRows),rows[0],sharedRows[0]];
}

export function poseViews() {
    function empty(buffer) {
        try { world.setPoses([],new Float64Array(buffer));return "ok"; }
        catch (error) { return error.name; }
    }
    return [empty(new ArrayBuffer(0)),empty(new SharedArrayBuffer(0))];
}
