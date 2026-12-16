import {console, gps, permissions, saves, ui, world, WorldMap} from 'judas';
import {geo, sites, textures} from './tile.js';
import {distance, eligible, observe, radius, validProfile} from './survey.js';

const slot = 'patrol';
const messages = {
    inactive: 'GPS paused. Use touch or start GPS again.',
    disabled: 'Location is off. Touch still works.',
    unavailable: 'GPS unavailable. Touch still works.',
    approximate: 'Approximate location. Touch still works.',
    undeclared: 'Touch mode. This APK has no location access.',
    denied: 'Location denied. Touch still works.',
    revoked: 'Access revoked. Touch still works.',
    notRequested: 'Touch ready. GPS is optional.',
    pending: 'Waiting for Android permission.',
    listening: 'Searching for GPS. Touch still works.',
    coarse: 'Low accuracy. Tap a portal instead.',
    stale: 'Old GPS fix ignored. Touch still works.',
    invalid: 'Invalid fix ignored. Touch still works.',
    jump: 'GPS jump ignored. Touch still works.',
    outside: 'Outside this map. Tap a portal instead.',
    confirming: 'Hold still for a second reading.',
    tracking: 'GPS active. Tap a portal for touch mode.',
    inside: 'Position confirmed. Seal the portal.'
};

export default class Patrol {
    constructor() {
        this.sealed = [];
        this.touch = {x: (geo.min.x + geo.max.x) / 2, z: (geo.min.z + geo.max.z) / 2};
        this.destination = null;
        this.fix = null;
        this.active = false;
        this.started = false;
        this.waiting = null;
        this.resetArmed = false;
        this.loaded = false;
        this.note = 'Loading progress';
        this.access = '';
        this.elements = {};
        this.last = {};
    }
    start() {
        const hud = this.doc = ui.get('patrol');
        this.map = new WorldMap(hud.get('map'), geo);
        for (const site of sites) this.map.placeMarker(hud.get(site.id), site);
        this.arrange();
        // Reading a grant on a cold launch never enters GPS mode.
        const grant = permissions.status('location');
        this.hasGps = grant.state !== 'unavailable' && grant.state !== 'undeclared';
        this.access = grant.precision === 'approximate' ? 'approximate' : grant.state;
        this.report('boot');
        this.request('list');
        this.display();
    }
    arrange() {
        const view = world.viewport;
        const wide = view.width > view.height;
        if (wide === this.wide) return;
        this.wide = wide;
        this.doc.referenceSize = wide ? {x: 1408, y: 844} : {x: 720, y: 1400};
        function move(e, x, y) { e.setLayout({offset: {x, y}}); }
        move(this.doc.get('heading'), wide ? 722 : 34, wide ? 103 : 31);
        move(this.doc.get('map'), 34, wide ? 34 : 164);
        move(this.doc.get('controls'), wide ? 722 : 34, wide ? 278 : 971);
    }
    report(event) {
        // Keep device fixes and location history out of logs.
        console.log('PATROL ' + JSON.stringify({event, sealed: this.sealed.length, access: this.access,
            input: this.active ? 'gps' : 'touch', ready: this.target()?.id || ''}));
    }
    request(name) {
        if (this.waiting) return;
        try {
            const token = name === 'list' ? saves.refresh() : name === 'load' ? saves.load(slot) :
                saves.save(slot, {name: 'Rift Patrol', progress: {sealed: this.sealed.slice()}});
            this.waiting = {name, token};
            if (name === 'save') this.note = 'Saving...';
        } catch (error) {
            this.note = 'Save unavailable';
            this.report('request-failed');
        }
    }
    pollSave() {
        if (!this.waiting) return;
        const q = saves.status(this.waiting.token);
        if (q && !['failed', 'completed', 'cancelled'].includes(q.state)) return;
        const name = this.waiting.name;
        this.waiting = null;
        if (!q || q.state !== 'completed') {
            this.note = name === 'save' ? 'Save failed' : 'Load failed';
            this.report(name + '-failed');
            return;
        }
        if (name === 'list' && saves.exists(slot)) { this.request('load'); return; }
        if (name === 'load') {
            if (q.progressVersion !== saves.progressVersion || !validProfile(q.progress, sites)) {
                this.note = 'Check saved data';
                this.report('invalid-profile');
                return;
            }
            this.sealed = q.progress.sealed.slice();
        }
        this.loaded = true;
        this.note = name === 'save' ? 'Saved' : name === 'list' ? 'New patrol' :
                    q.recovered ? 'Recovered' : 'Restored';
        this.report(name + '-completed');
    }
    target() {
        if (this.active) return this.fix?.ready ? this.fix.target : null;
        return this.destination ? null : eligible(sites, this.sealed, this.touch, 0);
    }
    touchMode() {
        if (this.started) gps.stop();
        this.active = false;
        this.started = false;
        this.fix = null;
        this.destination = null;
    }
    useGps() {
        this.touchMode();
        this.active = true;
        this.checkGps(permissions.request('location'));
    }
    checkGps(grant) {
        const before = this.access;
        if (grant.state === 'pending') {
            this.access = 'pending';
            this.fix = null;
        } else if (grant.state !== 'granted' || grant.precision !== 'precise') {
            this.access = grant.state === 'granted' ? 'approximate' : grant.state;
            this.touchMode();
        } else {
            const reading = this.started ? gps.read() : gps.start();
            this.started = true;
            this.fix = observe(geo, sites, this.sealed, this.fix, reading);
            this.access = this.fix.reason;
            if (['disabled', 'inactive', 'unavailable', 'undeclared', 'revoked', 'approximate', 'denied'].includes(this.access))
                this.touchMode();
        }
        if (before !== this.access) this.report('access');
    }
    seal() {
        // Re-check at the action boundary. A stale on-screen button grants nothing.
        const previous = this.target();
        if (this.active) this.checkGps(permissions.status('location'));
        const current = this.target();
        if (!current || previous?.id !== current.id) return;
        this.sealed.push(current.id);
        this.fix = null;
        this.report('sealed-' + current.id);
        if (this.sealed.length === sites.length) this.touchMode();
        this.request('save');
    }
    onUI(e) {
        if (e.document !== 'patrol' || e.type !== 'click' || this.waiting) return;
        if (!this.loaded) { this.request('list'); return; }
        const site = sites.find(s => s.id === e.element);
        if (site && !this.sealed.includes(site.id)) {
            this.touchMode();
            if (this.hasGps) this.access = 'touch';
            this.destination = site;
            this.report('travel-' + site.id);
        } else if (e.element === 'locate') {
            if (this.active) { this.touchMode(); this.access = 'touch'; }
            else this.useGps();
        } else if (e.element === 'save') {
            this.resetArmed = false;
            this.request('save');
        } else if (e.element === 'seal') {
            if (this.sealed.length < sites.length) this.seal();
            else if (!this.resetArmed) this.resetArmed = true;
            else {
                this.sealed = [];
                this.resetArmed = false;
                this.access = 'touch';
                this.request('save');
            }
        }
        this.display();
    }
    update(dt) {
        if (!this.destination) return;
        const end = this.destination;
        const left = distance(end, this.touch);
        const amount = Math.min(1, Math.min(dt, .08) * 310 / Math.max(.1, left));
        this.touch.x += (end.x - this.touch.x) * amount;
        this.touch.z += (end.z - this.touch.z) * amount;
        if (amount === 1) {
            this.destination = null;
            this.report('arrived');
        }
        this.display();
    }
    uiUpdate(dt) {
        this.arrange();
        if (this.waiting) { this.pollSave(); this.display(); }
        if (this.active) {
            this.pollIn = (this.pollIn || 0) - dt;
            if (this.pollIn <= 0) {
                this.pollIn = .2;
                this.checkGps(permissions.status('location'));
                this.display();
            }
        }
    }
    set(id, property, value) {
        const key = id + '.' + property;
        if (this.last[key] !== value) {
            this.last[key] = value;
            const element = this.elements[id] || (this.elements[id] = this.doc.get(id));
            element[property] = value;
        }
    }
    display() {
        const count = this.sealed.length, done = count === sites.length;
        const target = this.target();
        const moving = this.destination;
        const interactive = this.loaded && !this.waiting;
        this.set('total', 'text', count + ' / ' + sites.length);
        this.set('badge', 'text', this.note);
        this.set('location', 'text', this.access === 'touch' || this.access === 'granted' ?
            'Touch ready. GPS is optional.' : messages[this.access] || 'Touch ready.');
        const title = !this.loaded ? (this.waiting ? 'Opening patrol' : 'Progress unavailable') :
            done ? 'All portals sealed' : target ? target.name : moving ? 'Flying to ' + moving.name :
            this.active ? 'Survey in progress' : 'Choose a portal';
        this.set('title', 'text', title);
        this.set('help', 'text', !this.loaded ? 'Keep this profile safe until it loads.' :
            done ? 'The district is clear. Your next shift is optional.' :
            target ? 'In range. Seal the portal to secure this site.' :
            moving ? 'Drone inbound. You can redirect it at any time.' :
            'Tap a numbered ring to send your drone.');
        this.set('seal', 'text', !this.loaded ? 'Retry load' : done ?
            (this.resetArmed ? 'Confirm new patrol' : 'New patrol') : 'Seal portal');
        this.set('seal', 'enabled', !this.waiting && (!this.loaded || done || !!target));
        this.set('locate', 'text', this.active ? 'Use touch' : 'Use GPS');
        this.set('locate', 'enabled', interactive && !done && this.hasGps);
        this.set('save', 'enabled', interactive);
        for (const s of sites) {
            const closed = this.sealed.includes(s.id);
            this.set(s.id, 'enabled', interactive && !closed);
            this.set(s.id + 'Icon', 'texture', closed ? textures.closed :
                target?.id === s.id || moving?.id === s.id ? textures.selected : textures.open);
            this.set(s.id + 'Num', 'visible', !closed);
        }
        const point = this.active ? this.fix?.point : this.touch;
        // The selected ring itself is the position indicator on arrival.
        const marker = this.doc.get('drone');
        const onMarker = point && sites.some(s => this.sealed.includes(s.id) && distance(point, s) < radius);
        if (point && !target && !onMarker && !done) this.map.placeMarker(marker, point);
        else marker.visible = false;
    }
    destroy() {
        this.touchMode();
    }
}
