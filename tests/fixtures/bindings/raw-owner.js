export default class {
    constructor() { this.state = {claimed: false}; }
    start() {
        globalThis.foreignReservation = globalThis.__judas('reservationCreate');
        this.state.claimed = globalThis.__judas('reservationAcquire', globalThis.foreignReservation, 'raw-target', 1);
    }
}
