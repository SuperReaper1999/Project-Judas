import {console} from 'judas';

// A fixed two-ticket run. One sheet is reserved per order at start.
// Only plain data crosses the save boundary. Never look up code by a saved name.
function exact(record, fields) {
    if (!record || typeof record !== 'object' || Array.isArray(record)) return false;
    const keys = Object.keys(record);
    return keys.length === fields.length && fields.every(key => keys.includes(key));
}

function validate(s, owner) {
    if (!exact(s, ['version', 'owner', 'tick', 'sheets', 'prints', 'first', 'second'])) return 'batch shape';
    if (s.version !== 1 || s.owner !== owner) return 'stale batch';
    if (!Number.isInteger(s.tick) || s.tick < 0 || s.tick > 12) return 'clock';
    const fields = ['id', 'op', 'due', 'status'];
    if (!exact(s.first, fields) || !exact(s.second, fields)) return 'ticket shape';
    if (s.first.id === s.second.id) return 'duplicate ticket';
    if (s.first.id !== 1 || s.first.due !== 6 || s.second.id !== 2 || s.second.due !== 12)
        return 'stale ticket';
    let printed = 0;
    let refunded = 0;
    for (const order of [s.first, s.second]) {
        if (order.op !== 'print.label') return 'unknown operation';
        if (order.status === 'cancelled') refunded++;
        else if (order.status === 'printed' && order.due <= s.tick) printed++;
        else if (order.status !== 'pending' || order.due <= s.tick) return 'ticket phase';
    }
    // The clock stops as soon as there is no pending ticket.
    if ((refunded === 2 && s.tick >= 6) || (s.second.status === 'cancelled' && s.tick === 12))
        return 'clock';
    if (s.sheets !== refunded || s.prints !== printed) return 'inventory';
    return '';
}

export default class PrintShop {
    constructor({entity}) {
        this.owner = entity.id;
        this.ready = false;
    }

    start() {
        this.state = {
            version: 1, owner: this.owner, tick: 0, sheets: 0, prints: 0,
            first: {id: 1, op: 'print.label', due: 6, status: 'pending'},
            second: {id: 2, op: 'print.label', due: 12, status: 'pending'}
        };
        this.ready = true;
    }

    restore() {
        const error = validate(this.state, this.owner);
        this.ready = !error;
        if (error) console.log('PrintShop rejected ' + this.owner + ' ' + error);
    }

    cancel(id) {
        if (!this.ready) return false;
        const s = this.state;
        const order = id === 1 ? s.first : id === 2 ? s.second : null;
        if (!order || order.status !== 'pending') return false;
        order.status = 'cancelled';
        s.sheets++;
        return true;
    }

    fixedUpdate() {
        if (!this.ready) return;
        const s = this.state;
        if (s.first.status !== 'pending' && s.second.status !== 'pending') return;
        s.tick++;
        for (const order of [s.first, s.second]) {
            if (order.status !== 'pending' || order.due !== s.tick) continue;
            order.status = 'printed';
            s.prints++;
        }
    }
}
