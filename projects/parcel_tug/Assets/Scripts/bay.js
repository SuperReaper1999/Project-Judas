import {input, saves, scenes, world, ui, console} from 'judas';

export const properties = {
    buffer: {type:'entity', default:null},
    carrier: {type:'entity', default:null},
    cover: {type:'entity', default:null}
};

export default class {
    /** @param {import('judas').ScriptContext<Record<'buffer'|'carrier'|'cover',import('judas').Entity|null>>} context */
    constructor({properties}) {
        if (!properties.buffer || !properties.carrier || !properties.cover)
            throw new Error('Assign the cargo buffer, hull and service cover.');
        this.parts = {buffer:properties.buffer, carrier:properties.carrier, cover:properties.cover};
        this.closeView = false;
        /** @type {{dispatched:boolean, lifted:boolean, firstContact:{section:string,point:import('judas').Vec3}|null}} */
        this.state = {dispatched:false, lifted:false, firstContact:null};
    }
    fixedUpdate() {
        if (input.pressed('dispatch') && !this.state.dispatched &&
            this.parts.carrier.fracture && this.parts.cover.deformable) {
            this.parts.buffer.applyImpulse({x:0,y:0,z:1800});
            this.state.dispatched = true;
        }
        if (input.pressed('lift') && !this.state.lifted) {
            const cover = this.parts.cover.deformable;
            const mounts = cover && cover.state.attachments;
            if (cover && mounts && mounts.length === 2 && mounts.every(mount => mount.released))
                this.state.lifted = cover.impulse({x:14,y:17,z:0});
        }
        if (input.pressed('inspect')) {
            this.closeView = !this.closeView;
            this.inspect();
        }
    }
    /** @param {import('judas').ContactEvent} event */
    onCollisionEnter(event) {
        const other = event.other;
        if (!other || this.state.firstContact) return;
        const hull = this.parts.carrier.fracture;
        const part = hull && hull.state.parts.find(p => p.entity && p.entity.id === other.id);
        if (part) this.state.firstContact = {section:part.key, point:event.point};
    }
    inspect() {
        const hull = this.parts.carrier.fracture, cover = this.parts.cover.deformable;
        if (!hull || !cover) return;
        const f = hull.state, p = cover.state;
        console.log('Tug inspection ' + JSON.stringify({
            dispatched:this.state.dispatched, lifted:this.state.lifted, firstContact:this.state.firstContact,
            buffer:this.parts.buffer.transform.position,
            revision:f.revision,
            sections:f.parts.map(s => ({key:s.key, component:s.component, position:s.entity?.transform.position, rotation:s.entity?.transform.rotation, velocity:s.entity?.velocity})),
            seams:f.interfaces.map(b => ({key:b.key,connected:b.connected,broken:b.broken,
                translation:b.plasticTranslation,rotation:b.plasticRotation,work:b.plasticWork})),
            mounts:p.attachments, coverMin:p.minimum, coverMax:p.maximum, coverMass:p.mass
        }));
    }
    uiUpdate() {
        const hud = ui.get('bay'), hull = this.parts.carrier.fracture, cover = this.parts.cover.deformable;
        if (hud && hull && cover) {
            const seams = hull.state.interfaces, mounts = cover.state.attachments;
            const nose = seams.find(b => b.key === 'nose-web');
            const crush = nose ? (100 * Math.hypot(nose.plasticTranslation.x,nose.plasticTranslation.y,
                                                     nose.plasticTranslation.z)).toFixed(1) + ' cm' : 'unavailable';
            const free = mounts.length === 2 && mounts.every(m => m.released);
            const prompt = !this.state.dispatched ? 'Space    Send the red block into the parked tug' :
                !this.state.firstContact ? 'Watch the yellow cover as the block hits' :
                this.state.lifted ? 'Cover lifted    /    Check the shape of the nose' :
                free ? 'P    Lift the loose yellow cover' : 'Watch the front crumple and the cover mounts release';
            hud.get('status').text = 'Impact test    /    ' + prompt + '\n' +
                'Permanent dent ' + crush + '    Hull joints ' + seams.filter(b => b.connected).length +
                '/3    Cover clips ' + mounts.filter(m => !m.released).length + '/2\n' +
                (this.closeView ? 'I    Wide view' : 'I    Inspect the nose') + '       K/L save/load       R reset';
        }
        if (input.pressed('restart')) scenes.reload();
        if (!saves.busy) {
            if (input.pressed('save')) saves.save('bay');
            if (input.pressed('load')) saves.load('bay');
        }
    }
    presentationUpdate() {
        const yaw=2.15, pitch=this.closeView ? -.49 : -.34, distance=this.closeView ? 2.5 : 5.3, h=distance*Math.cos(pitch);
        const hull = this.parts.carrier.fracture;
        const battery = hull && hull.state.parts.find(part => part.key === 'battery');
        const deck = battery && battery.entity;
        const forward = deck ? deck.presentedTransform.position.z : 0;
        const focus = this.closeView ? 1.0 : .35;
        world.setView({position:{x:h*Math.sin(yaw),y:.45-distance*Math.sin(pitch),z:forward-focus+h*Math.cos(yaw)},
            rotation:{w:Math.cos(yaw/2)*Math.cos(pitch/2),x:Math.cos(yaw/2)*Math.sin(pitch/2),
                      y:Math.sin(yaw/2)*Math.cos(pitch/2),z:-Math.sin(yaw/2)*Math.sin(pitch/2)}}, 55, {near:.1,far:65});
    }
    destroy() { world.clearView(); }
}
