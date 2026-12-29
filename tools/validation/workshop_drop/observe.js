import {console, input, saves, world} from 'judas';

export const properties = {
    rigid: {type:'entity', default:null},
    control: {type:'entity', default:null},
    crate: {type:'entity', default:null},
    tag: {type:'entity', default:null}
};

export default class {
    constructor({properties}) {
        this.parts = properties;
        this.state = {tick:0, rigid:false, control:false, crate:false};
    }
    onCollisionEnter(event) {
        if (!event.other) return;
        const id = event.other.id;
        if (this.parts.rigid.id === id) this.state.rigid = true;
        const a = this.parts.control.fracture, b = this.parts.crate.fracture;
        if (a && a.state.parts.some(p => p.entity && p.entity.id === id)) this.state.control = true;
        if (b && b.state.parts.some(p => p.entity && p.entity.id === id)) this.state.crate = true;
    }
    snapshot(frame) {
        const f = frame.state;
        return {
            error:f.error, revision:f.revision, seams:f.interfaces,
            parts:f.parts.map(s => ({key:s.key, component:s.component, removed:s.removed,
                position:s.entity?.transform.position, rotation:s.entity?.transform.rotation,
                velocity:s.entity?.velocity}))
        };
    }
    fixedUpdate() {
        const a = this.parts.control.fracture, b = this.parts.crate.fracture;
        const slip = this.parts.tag.deformable;
        if (!a || !b || !slip) return;
        this.state.tick++;
        const p = slip.state;
        console.log('Drop sample ' + JSON.stringify({
            bench:this.state, rigid:this.parts.rigid.transform.position,
            control:this.snapshot(a), crate:this.snapshot(b), mount:p.attachments[0], mountCount:p.attachments.length,
            low:p.minimum, high:p.maximum, contacts:p.contacts, error:p.error
        }));
    }
    uiUpdate() {
        if (!saves.busy) {
            if (input.pressed('save')) saves.save('drop');
            if (input.pressed('load')) saves.load('drop');
        }
    }
    presentationUpdate() {
        const pitch = -.21;
        world.setView({position:{x:0,y:1.02,z:2.42},
            rotation:{w:Math.cos(pitch/2),x:Math.sin(pitch/2),y:0,z:0}}, 48, {near:.1,far:30});
    }
    destroy() { world.clearView(); }
}
