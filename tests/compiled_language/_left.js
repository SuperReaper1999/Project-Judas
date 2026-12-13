import {initial, peer, read, change} from './_right.js';
export var eager = 31;
export let level = 4;
export function bump(amount) { level += amount; }
export function unit() { return 6; }
export function snapshot() { return [initial, peer, read(), level, change()]; }
export default level;
