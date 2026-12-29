import {console} from 'judas';

// One batch per slot. Only this.state survives a full-world load.
const shapingTicks = 16;
const firingTicks = 24;
const fields = ['recipe', 'version', 'phase', 'remaining', 'clay', 'cups'];

// Input is the engine's decoded JSON, never a live script instance.
export function kilnStatus(s) {
    if (!s || typeof s !== 'object' || Array.isArray(s)) return 'shape';
    const keys = Object.keys(s);
    if (keys.length !== fields.length || !fields.every(name => keys.includes(name))) return 'shape';
    if (s.recipe !== 'kiln.cup') return 'recipe';
    if (s.version !== 1) return 'version';
    if (s.phase !== 'shape' && s.phase !== 'fire' && s.phase !== 'done') return 'phase';
    const done = s.phase === 'done';
    const limit = s.phase === 'shape' ? shapingTicks : firingTicks;
    if (!Number.isInteger(s.remaining) ||
        (done ? s.remaining !== 0 : s.remaining < 1 || s.remaining > limit)) return 'remaining';
    if (s.clay !== 1 || s.cups !== (done ? 1 : 0)) return 'inventory';
    return 'ok';
}

export default class Kiln {
    constructor({entity}) {
        this.owner = entity.id;
    }

    start() {
        // The player has two lumps. Reserve one when the batch starts.
        this.state = {recipe: 'kiln.cup', version: 1, phase: 'shape',
                      remaining: shapingTicks, clay: 2, cups: 0};
        this.state.clay -= 1;
        this.running = true;
    }

    restore() {
        const status = kilnStatus(this.state);
        this.running = status === 'ok' && this.state.phase !== 'done';
        if (status !== 'ok') console.log('Kiln rejected ' + this.owner + ' ' + status);
    }

    fixedUpdate() {
        if (!this.running) return;
        const batch = this.state;
        batch.remaining -= 1;
        if (batch.remaining !== 0) return;
        if (batch.phase === 'shape') {
            batch.phase = 'fire';
            batch.remaining = firingTicks;
            return;
        }
        batch.cups += 1;
        batch.phase = 'done';
        this.running = false;
    }
}
