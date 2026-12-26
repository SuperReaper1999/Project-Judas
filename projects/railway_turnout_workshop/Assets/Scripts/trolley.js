import {input, saves, ui, world} from 'judas';
import {stem, through, diverging, berthInset, movement, poseAt, selectExit} from './turnout-route.js';

function label(port) {
    return port === stem ? 'Stem' : port === through ? 'Through' : 'Diverging';
}

export default class {
    constructor({entity}) {
        this.entity = entity;
        this.state = {selected:through, berth:stem, trip:null, switchResult:'ready'};
        this.saveRequest = null;
    }

    start() { this.status = ui.get('turnout_panel').get('status'); }
    restore() { this.start(); }

    fixedUpdate(dt) {
        const state = this.state;
        if (input.pressed('through')) state.switchResult = selectExit(state, through);
        if (input.pressed('diverging')) state.switchResult = selectExit(state, diverging);
        if (input.pressed('dispatch') && !state.trip) {
            const to = state.berth === stem ? state.selected : stem;
            state.trip = {from:state.berth, to, distance:berthInset};
            state.switchResult = 'ready';
        }
        const trip = state.trip;
        if (!trip) return;
        const route = movement(trip.from, trip.to);
        if (!route) throw Error('Missing authored turnout movement');
        const end = route.length - berthInset;
        trip.distance = Math.min(end, trip.distance + 6*dt);
        this.entity.moveKinematic(poseAt(route, trip.distance));
        if (trip.distance >= end) {
            state.berth = trip.to;
            state.trip = null;
        }
    }

    uiUpdate() {
        if (!saves.busy) {
            if (input.pressed('save')) this.saveRequest = saves.save('railway-turnout');
            else if (input.pressed('load')) this.saveRequest = saves.load('railway-turnout');
        }
        const {selected, berth, trip, switchResult} = this.state;
        const position = trip ? label(trip.from) + ' to ' + label(trip.to) : 'Parked at ' + label(berth);
        const lock = trip ? (switchResult === 'occupied' ? 'Turnout occupied. Switch request refused.' : 'Switch locked')
                          : 'Switch available';
        const status = this.saveRequest ? saves.status(this.saveRequest) : null;
        this.status.text = 'Railway Turnout Workshop\n'
            + '1  Through    2  Diverging    Space  Dispatch / return\n'
            + 'K  Save    L  Load\n'
            + 'Selected ' + label(selected) + '   |   ' + position + '\n' + lock
            + (status ? '\nSave / load ' + status.state + ' ' + (status.error || '') : '');
    }

    presentationUpdate() {
        world.setView({position:{x:14.25,y:48,z:-35.14},
            rotation:{x:-.60876143,y:0,z:0,w:.79335334}},48,{near:.1,far:160});
    }

    destroy() { world.clearView(); }
}
