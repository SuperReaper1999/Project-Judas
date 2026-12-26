import {stem, through, diverging, berthInset, movement} from './turnout-route.js';

export const trolleys = ['amber', 'blue'];
const branches = {amber:through, blue:diverging};

export function initialQueue() {
    return {
        berths:{amber:stem, blue:diverging},
        waiting:{amber:null, blue:null},
        ticket:0,
        trip:null,
        notice:'Choose a trolley to dispatch.',
    };
}

export function requestRoute(state, trolley, destination) {
    if (!trolleys.includes(trolley)) return 'Invalid trolley.';
    const berth = state.berths[trolley];
    const opposite = berth === stem ? branches[trolley] : stem;
    const to = destination === undefined ? opposite : destination;
    if (to !== opposite || !movement(berth, to)) return 'Invalid destination.';
    if (state.trip?.trolley === trolley) return 'Turnout occupied. Request refused.';
    if (state.waiting[trolley]) return 'Trolley already queued.';
    state.waiting[trolley] = {to, ticket:++state.ticket};
    return 'Request queued.';
}

export function cancelRoute(state, trolley) {
    if (!trolleys.includes(trolley)) return 'Invalid trolley.';
    if (state.trip?.trolley === trolley) return 'Turnout occupied. Release refused.';
    if (!state.waiting[trolley]) return 'Trolley has no queued request.';
    state.waiting[trolley] = null;
    return 'Queued request cancelled.';
}

export function grantNext(state) {
    if (state.trip) return;
    let next = null;
    for (const trolley of trolleys) {
        const request = state.waiting[trolley];
        const other = trolley === 'amber' ? 'blue' : 'amber';
        if (!request || state.berths[other] === request.to) continue;
        if (!next || request.ticket < state.waiting[next].ticket) next = trolley;
    }
    if (!next) return;
    state.trip = {trolley:next, from:state.berths[next], to:state.waiting[next].to, distance:berthInset};
    state.waiting[next] = null;
}
