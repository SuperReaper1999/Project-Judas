// @judas-standalone
function start(parcel) {
    parcel.velocity = {x: 0, y: 0, z: -12};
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
