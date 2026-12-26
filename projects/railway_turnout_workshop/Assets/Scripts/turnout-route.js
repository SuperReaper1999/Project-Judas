import {turnout} from './track.js';

const [stem, through, diverging] = turnout.ports.map(port => port.id);
export {stem, through, diverging};
export const berthInset = 1.25;

const routes = turnout.movements.map(({from, to, points}) => {
    const stations = [0];
    for (let i = 1; i < points.length; i++) {
        const a = points[i-1], b = points[i];
        stations.push(stations[i-1] + Math.hypot(b[0]-a[0], b[1]-a[1], b[2]-a[2]));
    }
    return {from, to, points, stations, length:stations[stations.length-1]};
});

export function movement(from, to) {
    return routes.find(route => route.from === from && route.to === to);
}

export function selectExit(state, port) {
    if (port !== through && port !== diverging) return 'invalid';
    if (state.trip) return 'occupied';
    state.selected = port;
    return 'selected';
}

export function poseAt(route, metres) {
    const {stations, points} = route;
    let i = 1;
    while (i < stations.length-1 && metres > stations[i]) i++;
    const a = points[i-1], b = points[i];
    const t = (metres - stations[i-1]) / (stations[i] - stations[i-1]);
    // The trolley backs toward the stem while keeping its body facing the exits.
    const direction = route.from === stem ? 1 : -1;
    const yaw = Math.atan2(direction * (a[0]-b[0]), direction * (a[2]-b[2]));
    return {
        position: {
            x:a[0]+t*(b[0]-a[0]), y:a[1]+t*(b[1]-a[1])+.51, z:a[2]+t*(b[2]-a[2]),
        },
        rotation: {x:0, y:Math.sin(yaw*.5), z:0, w:Math.cos(yaw*.5)},
    };
}
