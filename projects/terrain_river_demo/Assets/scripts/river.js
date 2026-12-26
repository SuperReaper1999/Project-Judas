import { console, input, saves, ui, world } from 'judas';

export const properties = { enabled: { type: 'boolean', default: true } };

export default class {
    /** @param {import('judas').ScriptContext<{enabled: boolean}>} context */
    constructor({entity, properties}) {
        this.entity = entity;
        this.state = {running: properties.enabled, held: .25, steps: 0, lastEdit: 'READY', editCount: 0};
    }

    camera() {
        world.setView({position: {x: 0, y: 6, z: 9}, rotation: {w: .970137, x: -.242566, y: 0, z: 0}}, 48);
    }

    start() {
        if (typeof this.state.lastEdit !== 'string') this.state.lastEdit = 'READY';
        if (!Number.isFinite(this.state.editCount)) this.state.editCount = 0;
        this.hud = ui.get('river_hud');
        if (this.hud) this.hud.modal = false;
        this.camera();
    }

    restore() {
        this.start();
        const grid = this.entity.gridWater;
        if (grid) console.log('RIVER_RESTORED ' + JSON.stringify({state: this.state, water: grid.state}));
    }

    presentationUpdate() { this.camera(); }

    uiUpdate() {
        const grid = this.entity.gridWater;
        if (!this.hud || !grid) return;
        const s = grid.state;
        if (!s) return;
        this.hud.get('hud_title').text = 'RIVER   /   PUMP ' + (this.state.running ? 'ON' : 'OFF');
        this.hud.get('hud_status').text = 'In +' + s.addedQuantity.toFixed(2) +
            '    Out -' + s.removedQuantity.toFixed(2) + '    Tank ' + this.state.held.toFixed(2) + ' / 0.50 m3';
        const bed = world.entity('1')?.terrain.state;
        this.hud.get('hud_edit').text = 'Bed  ' + (bed?.busy ? 'WORKING' : this.state.lastEdit) +
            '    Displaced water  ' + s.storedDisplacement.toFixed(3) + ' m3';
    }

    update() {
        if (input.pressed('save')) this.request = saves.save('terrain-river');
        if (input.pressed('load')) this.request = saves.load('terrain-river');
    }

    /** @param {"raise"|"lower"|"paint"} kind */
    editBed(kind) {
        const terrain = world.entity('1')?.terrain;
        const bed = terrain?.state;
        if (!terrain || !bed?.ready || bed.busy) {
            this.state.lastEdit = 'WAIT AND RETRY';
            return;
        }
        try {
            const accepted = terrain.surfaceBrush({x: 0, y: 0, z: 0},
                {kind, radius: 1.4, strength: kind === 'paint' ? 1 : .6, layer: 1});
            this.state.lastEdit = accepted ? 'LAST ' + kind.toUpperCase() : 'WAIT AND RETRY';
            if (accepted) this.state.editCount++;
        } catch (_) {
            this.state.lastEdit = 'REJECTED';
        }
    }

    /** @param {number} dt */
    fixedUpdate(dt) {
        const water = this.entity.gridWater;
        if (!water) throw new Error('Attach the river pump to an Advanced water body.');
        if (input.pressed('flow')) this.state.running = !this.state.running;
        if (input.pressed('raise')) this.editBed('raise');
        else if (input.pressed('lower')) this.editBed('lower');
        else if (input.pressed('paint')) this.editBed('paint');
        if (this.state.running) {
            const quota = .3 * dt;
            // The outlet returns a signed receipt. Keep any water the inlet could not take.
            const room = Math.max(0, .5 - this.state.held);
            const removed = -water.changeVolume({x: 3.6, y: .6, z: 0}, -Math.min(quota, room), .7);
            this.state.held += removed;
            const added = water.changeVolume({x: -3.6, y: 1.35, z: 0}, Math.min(this.state.held, quota), .7);
            this.state.held -= added;
        }
        this.state.steps++;
    }
}
