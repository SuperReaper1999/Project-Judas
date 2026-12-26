import {input, saves, scenes, ui, world} from 'judas';

export const properties = {
    leftDriver: {type:'entity', default:null},
    rightDriver: {type:'entity', default:null},
    leftShell: {type:'entity', default:null},
    rightShell: {type:'entity', default:null}
};

const rollerRadius = .28;

// Convert a signed line-speed request into a bounded electric source input.
/** @param {number} lever @param {number} targetSpeed @param {number} angularVelocity */
function motorInput(lever, targetSpeed, angularVelocity) {
    if (!lever) return 0;
    return Math.max(-1, Math.min(1, 1.6 * (lever * targetSpeed - rollerRadius * angularVelocity)));
}

/** @param {import('judas').Entity|null} roller @param {import('judas').Entity|null} shell */
function trackBank(roller, shell) {
    const driver = roller && roller.wheel;
    if (!driver || !shell) throw new Error('Assign the middle roller and tread shell for each bank.');
    return {driver, tread:shell.material('*'), previousAngle:driver.state.angle};
}

export default class {
    /** @param {import('judas').ScriptContext<Record<'leftDriver'|'rightDriver'|'leftShell'|'rightShell',import('judas').Entity|null>>} context */
    constructor({entity, properties}) {
        this.parts = properties;
        /** @type {ReturnType<typeof trackBank>[]} */
        this.banks = [];
        /** @type {import('judas').Entity[]} */
        this.rollers = [];
        this.entity = entity;
        this.state = {independentLevers:false};
    }

    bindRunningGear() {
        const children = this.entity.children;
        this.rollers = children.filter(child => child.wheel);
        this.banks = [
            trackBank(this.parts.leftDriver, this.parts.leftShell),
            trackBank(this.parts.rightDriver, this.parts.rightShell)
        ];
    }

    start() { this.bindRunningGear(); }
    restore() { this.bindRunningGear(); }

    driveRequest() {
        const drive = input.axis('left_lever');
        if (this.state.independentLevers) return [drive, input.axis('right_lever')];
        const turn = input.axis('turn');
        const scale = Math.max(1, Math.abs(drive + turn), Math.abs(drive - turn));
        return [(drive + turn) / scale, (drive - turn) / scale];
    }

    fixedUpdate() {
        for (const bank of this.banks) bank.previousAngle = bank.driver.state.angle;
        if (input.pressed('switch_controls')) this.state.independentLevers = !this.state.independentLevers;
        const [left, right] = this.driveRequest();
        const brake = input.held('brake');
        const power = this.entity.powertrain;
        if (!power) throw new Error('Attach the haul controls to the twin-drive chassis.');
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
            if (input.pressed('save')) saves.save('haul');
            if (input.pressed('load')) saves.load('haul');
        }
        const panel = ui.get('yard');
        const power = this.entity.powertrain;
        if (panel && power) {
            const shafts = power.state.shafts;
            const loaded = this.rollers.filter(child => {
                const state = child.wheel && child.wheel.state;
                return state && state.contact && state.normalForce > 0;
            }).length;
            /** @param {import('judas').PowertrainState['shafts'][number]} shaft */
            const rim = shaft => (rollerRadius * shaft.angularVelocity).toFixed(1);
            const controls = this.state.independentLevers
                ? 'LEVERS   W/S left   ·   Up/Down right'
                : 'DRIVE   W/S travel   ·   A/D turn';
            panel.get('telemetry').text = 'HAUL COURSE   /   Crossbars · 3% grade · loading pad\n' +
                controls + '   ·   M switch   ·   Space brake\n' +
                'L ' + rim(shafts[1]) + ' m/s    R ' + rim(shafts[4]) + ' m/s    Loaded ' + loaded + '/6\n' +
                'K save    L load    R restart';
        }
    }

    /** @param {number} dt @param {number} alpha */
    presentationUpdate(dt, alpha) {
        // Eight repeating tread pitches pass a mark per physical roller turn.
        // Absolute wheel phase survives a cold load; angle wrap is an integer UV repeat.
        for (const bank of this.banks) {
            const change = bank.driver.state.angle - bank.previousAngle;
            const angle = bank.previousAngle + alpha * Math.atan2(Math.sin(change), Math.cos(change));
            const phase = -8 * angle / (2 * Math.PI);
            bank.tread.set({uvOffset:{x:phase - Math.floor(phase), y:0}});
        }
        const p = this.entity.presentedTransform.position;
        const yaw = .65, pitch = -.4, distance = 5.8;
        const h = distance * Math.cos(pitch);
        world.setView({position:{x:p.x+h*Math.sin(yaw), y:p.y+.18-distance*Math.sin(pitch), z:p.z+h*Math.cos(yaw)},
            rotation:{w:Math.cos(yaw/2)*Math.cos(pitch/2), x:Math.cos(yaw/2)*Math.sin(pitch/2),
                y:Math.sin(yaw/2)*Math.cos(pitch/2), z:-Math.sin(yaw/2)*Math.sin(pitch/2)}}, 56, {near:.1, far:130});
    }
    destroy() { world.clearView(); }
}
