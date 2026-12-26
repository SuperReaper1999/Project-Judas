import Rider, {properties as riderProperties} from './rider.js';
import {input, saves, scenes, ui, world} from 'judas';

export const properties = {
    ...riderProperties,
    steerBearingDeg: {type: 'number', default: 15},
    cameraDistanceM: {type: 'number', default: 4.3}
};

export default class PlayerRider extends Rider {
    /** @param {import('judas').ScriptContext<{front:import('judas').Entity|null,rear:import('judas').Entity|null,assist:boolean,cruiseMps:number,maxTurnDegPerSec:number,rearBrakeNm:number,steerBearingDeg:number,cameraDistanceM:number}>} context */
    constructor(context) {
        super(context);
        this.controls = context.properties;
        this.loadRequested = false;
    }

    start() {
        super.start();
        saves.refresh();
    }

    fixedUpdate() {
        const bearing = Math.max(0, Math.min(20, this.controls.steerBearingDeg));
        this.state.headingDeg = input.axis('bike_steer') * bearing;
        this.state.braking = input.held('bike_brake');
        super.fixedUpdate();
        // P2 requests cruise torque. With the accelerator released, coast before physics consumes it.
        if (!input.held('bike_throttle') && !this.state.braking) {
            const rear = this.controls.rear && this.controls.rear.wheel;
            if (rear && rear.settings.chassisId === this.entity.id) rear.set({driveTorque: 0});
        }
    }

    uiUpdate() {
        if (input.pressed('bike_reset')) scenes.reload();
        if (input.pressed('bike_load')) this.loadRequested = true;
        if (!saves.busy) {
            if (this.loadRequested) {
                this.loadRequested = false;
                if (saves.exists('practice')) saves.load('practice');
            } else if (input.pressed('bike_save')) {
                saves.save('practice');
            }
        }
        const panel = ui.get('ride');
        if (!panel) return;
        const q = this.entity.transform.rotation;
        const lean = Math.atan2(-2 * (q.x*q.y + q.w*q.z), 1 - 2 * (q.x*q.x + q.z*q.z)) * 180 / Math.PI;
        const v = this.entity.velocity;
        const front = this.controls.front && this.controls.front.wheel;
        const rear = this.controls.rear && this.controls.rear.wheel;
        const f = front && front.state;
        const r = rear && rear.state;
        const fLoaded = f && f.contact && f.normalForce > 0;
        const rLoaded = r && r.contact && r.normalForce > 0;
        const speed = panel.get('speed'), attitude = panel.get('lean'), support = panel.get('support');
        if (speed) speed.text = (3.6 * Math.hypot(v.x,v.y,v.z)).toFixed(1) + ' km/h';
        if (attitude) attitude.text = 'Lean  ' + Math.abs(lean).toFixed(1) + ' deg' +
            (Math.abs(lean) < .05 ? '' : lean > 0 ? ' R' : ' L');
        if (support) support.text = fLoaded && rLoaded ? 'Both tyres loaded' :
            fLoaded ? 'Rear unloaded' : rLoaded ? 'Front unloaded' : 'No tyre support';
    }

    presentationUpdate() {
        // Level, offset chase view keeps the horizon steady as the frame banks.
        const p = this.entity.presentedTransform.position;
        const d = Math.max(3, Math.min(7, this.controls.cameraDistanceM));
        const yaw = .44, pitch = -.21;
        const h = Math.cos(pitch) * d;
        world.setView({
            position: {x:p.x + h * Math.sin(yaw), y:p.y + .16 - d * Math.sin(pitch), z:p.z - .35 + h * Math.cos(yaw)},
            rotation: {w:Math.cos(yaw/2)*Math.cos(pitch/2), x:Math.cos(yaw/2)*Math.sin(pitch/2),
                       y:Math.sin(yaw/2)*Math.cos(pitch/2), z:-Math.sin(yaw/2)*Math.sin(pitch/2)}
        }, 54, {near:.08, far:180});
    }

    destroy() { world.clearView(); }
}
