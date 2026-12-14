import * as all from './_same.js';
import {renamed, live, level, frozen, snapshot, bump, world} from './_same.js';
import * as original from './_left.js';
import * as ordered from './_order.js';

export function circular() {
    return [snapshot(), snapshot(), world === original];
}

export function relay() {
    const before = [renamed, live, level, frozen];
    bump(3);
    const after = [renamed, live, level, frozen];
    let status;
    try { all.live = 99; } catch (e) { status = e.name; }
    return [before, after, all.live, status, 'default' in all, Object.keys(all)];
}

export function liveAcrossCalls() {
    const views=[];
    function read() {return [level,original.level,renamed,all.live,world.level];}
    for (let i=0;i<6;i++) {
        views.push(()=>[i,read()]);
        bump(i);
        views.push([i,read()]);
    }
    return views.map(view=>typeof view==='function'?view():view);
}

export function evaluation() {
    return [ordered.log, Object.keys(ordered), ordered.tag, ordered.local];
}
