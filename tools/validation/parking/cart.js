import {input, saves, scenes, world, ui, console} from 'judas';

export const properties = {
    carrier: {type:'entity', default:null},
    cover: {type:'entity', default:null}
};

export default class {
    /** @param {import('judas').ScriptContext<Record<'carrier'|'cover',import('judas').Entity|null>>} context */
    constructor({properties}) {
        if (!properties.carrier || !properties.cover) throw new Error('Assign cart and service cover');
        this.carrier = properties.carrier;
        this.cover = properties.cover;
        this.state = {moves:0,remaining:0};
    }
    fixedUpdate() {
        const hull = this.carrier.fracture, panel = this.cover.deformable;
        if (!hull || !panel) return;
        const f = hull.state, body = f.parts[0]?.entity;
        if (!body || !f.parts.every(p => p.entity?.id === body.id)) return;
        if (input.pressed('dispatch') && this.state.moves < 3 && !this.state.remaining) {
            this.state.moves++;
            this.state.remaining = this.state.moves === 2 ? 4 : 10;
        }
        // Spread a push over fixed steps so the cover rides with the cart.
        if (this.state.remaining) {
            const speed = this.state.moves === 2 ? 1.4 : -4;
            const mass = f.parts.reduce((m,p) => m+p.mass,0);
            body.applyImpulse({x:0,y:0,z:mass*(speed-body.velocity.z)/this.state.remaining});
            this.state.remaining--;
        }
        if (input.pressed('inspect')) {
            const p = panel.state;
            console.log('Cart inspection ' + JSON.stringify({
                moves:this.state.moves, revision:f.revision, position:body.transform.position,
                velocity:body.velocity, ids:f.parts.map(s => s.entity?.id),
                components:f.parts.map(s => s.component),
                intact:f.interfaces.filter(s => s.connected && !s.broken).length,
                mounts:p.attachments, min:p.minimum, max:p.maximum
            }));
        }
    }
    uiUpdate() {
        const hud = ui.get('bay'), panel = this.cover.deformable;
        if (hud && panel) {
            const count = panel.state.attachments.filter(m => !m.released).length;
            const action = this.state.moves === 1 ? 'Back away' :
                this.state.moves === 3 ? 'Test complete' : 'Roll toward the stop';
            hud.get('status').text = 'Parcel cart    /    Cover clips ' + count + '/2\n' +
                (this.state.moves < 3 ? 'Space    ' : '') + action +
                '\nI inspect    K/L save/load    R reset';
        }
        if (input.pressed('restart')) scenes.reload();
        if (!saves.busy) {
            if (input.pressed('save')) saves.save('bay');
            if (input.pressed('load')) saves.load('bay');
        }
    }
    presentationUpdate() {
        const yaw=2.0, pitch=-.42, h=4.3*Math.cos(pitch);
        world.setView({position:{x:h*Math.sin(yaw),y:.45-4.3*Math.sin(pitch),z:-.55+h*Math.cos(yaw)},
            rotation:{w:Math.cos(yaw/2)*Math.cos(pitch/2),x:Math.cos(yaw/2)*Math.sin(pitch/2),
                      y:Math.sin(yaw/2)*Math.cos(pitch/2),z:-Math.sin(yaw/2)*Math.sin(pitch/2)}},55,{near:.1,far:65});
    }
    destroy() { world.clearView(); }
}
