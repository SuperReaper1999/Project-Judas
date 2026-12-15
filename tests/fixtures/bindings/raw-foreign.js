import {AITargetReservations} from 'judas';

export default class {
    constructor() { this.state = {rejected: 0, available: true}; }
    start() {
        this.targets = new AITargetReservations();
        for (const op of ['reservationAvailable', 'reservationAcquire', 'reservationRelease',
                          'reservationReleaseAll', 'reservationDispose']) {
            try {
                globalThis.__judas(op, globalThis.foreignReservation, 'raw-target', 1);
            } catch (error) {
                if (error.name !== 'ReferenceError' || error.message !== 'stale or foreign AI reservation scope')
                    throw error;
                this.state.rejected++;
            }
        }
    }
    fixedUpdate() { this.state.available = this.targets.available('raw-target'); }
}
