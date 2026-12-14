import Original from './subject.js';
import {world,console} from 'judas';
import {wheelsOf} from './vehicle-driver.js';
import {vehicles} from './layout.js';

export default class extends Original {
    fixedUpdate() {
        const tick = this.tick = (this.tick || 0) + 1;
        const chassis = world.entity(vehicles[this.state.selected].id);
        const wheels = wheelsOf(chassis);
        if (tick === 1) {
            const w = wheels[0].wheel, p = chassis.powertrain, before = w.settings, errors = [];
            try { w.configure({friction:before.friction*.5,damping:-1}); } catch(e) { errors.push(e.name); }
            try { w.set({brakeTorque:-1}); } catch(e) { errors.push(e.name); }
            try { p.set({links:[{name:'missing',enabled:true}]}); } catch(e) { errors.push(e.name); }
            const unchanged = w.settings.friction === before.friction && w.settings.damping === before.damping;
            w.enabled = false;
            const disabled = !w.enabled;
            w.enabled = true;
            const configured = w.configure({friction:before.friction*.75});
            const edited = Math.abs(w.settings.friction-before.friction*.75) < .00001;
            console.log('SERVICE '+JSON.stringify({errors,unchanged,disabled,enabled:w.enabled,
                valid:w.valid && p.valid && p.enabled,configured,edited,
                restored:w.configure({friction:before.friction})}));
        }
        super.fixedUpdate();
        if ([15,100,132,192].includes(tick)) {
            const v = chassis.velocity;
            console.log('SERVICE '+JSON.stringify({tick,id:chassis.id,speed:Math.hypot(v.x,v.y,v.z),
                wheels:wheels.map(w=>w.id),supported:wheels.filter(w=>w.wheel.state.contact).length,
                converged:chassis.powertrain.state.converged}));
        }
    }
}
