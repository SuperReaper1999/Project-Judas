import {input, saves, ui, world} from 'judas';
import {stem, through, berthInset, movement, poseAt} from './turnout-route.js';
import {trolleys, initialQueue, requestRoute, cancelRoute, grantNext} from './turnout-queue.js';

const labels = {amber:'Amber', blue:'Blue'};
function berthLabel(port) {
    return port === stem ? 'Stem' : port === through ? 'Through' : 'Diverging';
}

export default class {
    constructor({entity}) {
        this.amber = entity;
        this.state = initialQueue();
        this.saveRequest = null;
    }

    start() {
        this.actors = {amber:this.amber, blue:world.entity('60')};
        const panel = ui.get('shared_turnout_panel');
        panel.get('panel').setLayout({size:{x:488,y:194}});
        this.status = panel.get('status');
        this.status.setLayout({size:{x:464,y:172}});
    }
    restore() { this.start(); }

    fixedUpdate(dt) {
        const state = this.state;
        // The authored input order breaks ties when both requests arrive on one step.
        for (const trolley of trolleys) {
            if (input.pressed('cancel_'+trolley)) state.notice = cancelRoute(state,trolley);
            if (input.pressed('request_'+trolley)) state.notice = requestRoute(state,trolley);
        }

        grantNext(state);
        const trip = state.trip;
        if (!trip) return;
        const route = movement(trip.from,trip.to);
        const actor = this.actors[trip.trolley];
        const end = route.length - berthInset;
        if (trip.distance < end) {
            trip.distance = Math.min(end,trip.distance+6*dt);
            actor.moveKinematic(poseAt(route,trip.distance));
            return;
        }

        // Release only after the preceding physics interval has published the berth pose.
        const target = poseAt(route,end).position;
        const position = actor.transform.position;
        if (Math.hypot(position.x-target.x,position.y-target.y,position.z-target.z) > .001)
            throw Error('Trolley has not cleared the turnout.');
        state.berths[trip.trolley] = trip.to;
        state.trip = null;
        state.notice = labels[trip.trolley]+' reached its berth.';
    }

    describe(trolley) {
        const {trip, waiting, berths} = this.state;
        if (trip?.trolley === trolley)
            return berthLabel(trip.from)+' to '+berthLabel(trip.to);
        const location = berthLabel(berths[trolley]);
        return waiting[trolley] ? location+' | Waiting for '+berthLabel(waiting[trolley].to) : location;
    }

    uiUpdate() {
        if (!saves.busy) {
            if (input.pressed('save')) this.saveRequest = saves.save('railway-shared-turnout');
            else if (input.pressed('load')) this.saveRequest = saves.load('railway-shared-turnout');
        }
        const {trip, notice} = this.state;
        const lock = trip ? 'Reserved for '+labels[trip.trolley] : 'Turnout clear';
        const status = this.saveRequest ? saves.status(this.saveRequest) : null;
        this.status.text = 'Railway Shared Turnout\n'
            + '1  Request Amber    2  Request Blue\n'
            + '3  Cancel Amber    4  Cancel Blue    K  Save    L  Load\n'
            + 'Amber  '+this.describe('amber')+'\n'
            + 'Blue     '+this.describe('blue')+'\n'
            + lock+'\n'+notice
            + (status ? '\nSave / load '+status.state+' '+(status.error || '') : '');
    }

    presentationUpdate() {
        world.setView({position:{x:14.25,y:48,z:-35.14},
            rotation:{x:-.60876143,y:0,z:0,w:.79335334}},48,{near:.1,far:160});
    }

    destroy() { world.clearView(); }
}
