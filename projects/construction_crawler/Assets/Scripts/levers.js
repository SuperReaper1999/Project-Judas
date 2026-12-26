import {input, saves, scenes, ui, world} from 'judas';

const rollerRadius = .28;

// Convert a signed line-speed request into a bounded electric source input.
/** @param {number} lever @param {number} targetSpeed @param {number} angularVelocity */
function motorInput(lever, targetSpeed, angularVelocity) {
    if (!lever) return 0;
    return Math.max(-1, Math.min(1, 1.6 * (lever * targetSpeed - rollerRadius * angularVelocity)));
}

export default class {
    /** @param {import('judas').ScriptContext} context */
    constructor({entity}) { this.entity = entity; }

    fixedUpdate() {
        const left = input.axis('left_lever'), right = input.axis('right_lever');
        const brake = input.held('brake');
        const power = this.entity.powertrain;
        if (!power) throw new Error("Mount the crawler controls on the chassis with the twin-drive powertrain.");
        const shafts = power.state.shafts;
        // Shafts 1 and 4 are the driven middle rollers of the two 1:1 banks.
        const speed = left * right < 0 ? 1.15 : 2.3;
        power.set({
            sources: [
                {name: 'left', input: brake ? 0 : motorInput(left, speed, shafts[1].angularVelocity)},
                {name: 'right', input: brake ? 0 : motorInput(right, speed, shafts[4].angularVelocity)}
            ],
            brakes: [
                {name: 'left', engagement: brake ? 1 : left ? 0 : .65},
                {name: 'right', engagement: brake ? 1 : right ? 0 : .65}
            ]
        });
    }

    uiUpdate() {
        if (input.pressed('restart')) scenes.reload();
        if (!saves.busy) {
            if (input.pressed('save')) saves.save('yard');
            if (input.pressed('load')) saves.load('yard');
        }
        const panel = ui.get('yard');
        const power = this.entity.powertrain;
        if (panel && power) {
            const shafts = power.state.shafts;
            const loaded = this.entity.children.filter(child => {
                const state = child.wheel && child.wheel.state;
                return state && state.contact && state.normalForce > 0;
            }).length;
            /** @param {import('judas').PowertrainState['shafts'][number]} shaft */
            const rim = shaft => (rollerRadius * shaft.angularVelocity).toFixed(1);
            panel.get('telemetry').text = 'CRAWLER YARD   /   Electric site dumper\n' +
                'Left  ' + rim(shafts[1]) + ' m/s      Right  ' + rim(shafts[4]) + ' m/s     Loaded rollers  ' + loaded + '/6\n' +
                'W / S  left lever       Up / Down  right lever       Space  brake\nK / L  save / load       R  restart';
        }
    }

    presentationUpdate() {
        const p = this.entity.presentedTransform.position;
        const yaw = .65, pitch = -.4, distance = 5.8;
        const h = distance * Math.cos(pitch);
        world.setView({position:{x:p.x+h*Math.sin(yaw), y:p.y+.18-distance*Math.sin(pitch), z:p.z+h*Math.cos(yaw)},
            rotation:{w:Math.cos(yaw/2)*Math.cos(pitch/2), x:Math.cos(yaw/2)*Math.sin(pitch/2),
                y:Math.sin(yaw/2)*Math.cos(pitch/2), z:-Math.sin(yaw/2)*Math.sin(pitch/2)}}, 56, {near:.1, far:130});
    }
    destroy() { world.clearView(); }
}
