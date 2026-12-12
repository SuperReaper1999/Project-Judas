// @judas-standalone
export default class Delivery {
    constructor({entity}) {
        this.parcel = entity;
        this.state = {elapsed: 0, checkpoint: 0, done: 0, stiffness: 9};
    }

    start() {
        this.parcel.velocity = {x: 0, y: 0, z: -12};
    }

    fixedUpdate(dt) {
        let x = this.parcel.transform.position.x;
        let z = this.parcel.transform.position.z;
        let sideways = this.parcel.velocity.x;
        let speed = Math.hypot(Math.hypot(sideways, this.parcel.velocity.y), this.parcel.velocity.z);
        let lateral = x < 0 ? -x : x;
        if (this.state.done === 0) {
            let running = 0 < this.state.elapsed ? 1 : (.2 < speed ? 1 : 0);
            this.state.elapsed = this.state.elapsed + running * dt;
        }
        if (lateral < 9.2) {
            if (-23 < z) {
                if (z < -20) {
                    this.state.checkpoint = 1;
                }
            }
        }
        if (this.state.checkpoint === 1) {
            if (lateral < 4) {
                if (-62 < z) {
                    if (z < -46) {
                        if (speed < .4) {
                            this.state.done = 1;
                        }
                    }
                }
            }
        }

        // Steer toward the centreline without overriding forward contact.
        let acceleration = -this.state.stiffness * x - 6 * sideways;
        this.parcel.velocity = {
            x: sideways + acceleration * dt,
            y: this.parcel.velocity.y,
            z: this.parcel.velocity.z
        };
    }
}
