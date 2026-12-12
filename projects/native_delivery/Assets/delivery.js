// @judas-standalone
function start(parcel) {
    parcel.velocity = {x: 0, y: 0, z: -12};
}

// Damped steering toward the dock centreline. Preserve forward motion
// and let physical contact with the dock stop the parcel.
function fixedUpdate(parcel, dt) {
    let offset = parcel.transform.position.x;
    let sideways = parcel.velocity.x;
    let acceleration = -9 * offset - 6 * sideways;
    parcel.velocity = {
        x: sideways + acceleration * dt,
        y: parcel.velocity.y,
        z: parcel.velocity.z
    };
}

// @judas-fixed body=4003
function deliveryStep(body, progress) {
    let x = body[1];
    let z = body[2];
    let speed = body[3];
    let lateral = x < 0 ? -x : x;
    if (progress[2] === 0) {
        let running = 0 < progress[0] ? 1 : (.2 < speed ? 1 : 0);
        progress[0] = progress[0] + running*body[0];
    }
    if (lateral < 9.2) {
        if (-23 < z) {
            if (z < -20) {
                progress[1] = 1;
            }
        }
    }
    if (progress[1] === 1) {
        if (lateral < 4) {
            if (-62 < z) {
                if (z < -46) {
                    if (speed < .4) {
                        progress[2] = 1;
                    }
                }
            }
        }
    }
    return 3;
}
