import {level, unit, eager, bump} from './_left.js';
export const initial = [unit(), typeof eager];
export let peer = 'ready';
try { peer = level; } catch (e) { peer = e.name; }
export function read() { return level; }
export function change() { bump(2); return level; }
