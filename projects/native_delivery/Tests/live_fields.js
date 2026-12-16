// One behaviour on two identical actors. This is ordinary gameplay code.
// No script calls into the Inspector and no data is polled from the editor.
import {entity, world, ui, input, console} from 'judas';

export const properties = {
    ammo:       {type:'number', default:12},
    heldHeight: {type:'number', default:1.05},
    offHandY:   {type:'number', default:0, live:'state'},
    visible:    {type:'boolean',default:true},
    label:      {type:'string', default:'AMMO'},
    follow:     {type:'entity', default:null},
    ticks:      {type:'number', default:0, live:'state'},
    shared:     {type:'number', default:10, static:true},
    internal:   {type:'number', default:42, live:false},
    computed:   {type:'number', default:0, live:'instance'}
};

export default class Carrier {
    static shared = 10;
    constructor({entity: actor, properties}) {
        this.actor = actor;
        this.props = properties;
        this.prop = entity(Number(actor.id) + 10);
        this.ammo = properties.ammo;
        this.state = {ticks:properties.ticks, offHandY:properties.offHandY};
        this.side = actor.id === '10' ? 'A' : 'B';
        this.lastAttempt = 0;
        console.log('constructed ' + this.side);
    }
    get computed() { throw new Error('Inspector ran a getter'); }
    start() {
        if (this.side === 'A') input.pointerCapture = true;
        console.log('started ' + this.side);
    }
    fixedUpdate() {
        this.state.ticks++;
        if (this.ammo > 30 && this.lastAttempt !== this.ammo) {
            this.lastAttempt = this.ammo;
            console.log(this.side + ' cap requested ' + this.ammo);
        }
        const requested = this.ammo;
        const capped = Math.min(requested, 30);
        const result = (this.ammo = capped);
        if (result !== capped) throw new Error('assignment expression changed');
        if (this.ammo > 30) {
            // The held field should still be visible inside the callback.
            const key = 'ammo';
            this[key] = capped;
            Reflect.set(this, key, capped);
            Object.defineProperty(this, key, {value:capped});
            const copy = {...this};
            copy.ammo = capped;
            if (this.ammo !== requested || copy.ammo !== capped)
                throw new Error('held field changed or its lock escaped to a copy');
        }
        const p = this.props, origin = (p.follow || this.actor).transform.position;
        const y = p.heldHeight;
        this.prop.transform = {position:{x:origin.x,y:origin.y+y,z:origin.z+.43}};
        this.prop.renderVisible = p.visible;
        const a = this.actor.animation;
        if (a && a.info.ready) {
            a.ikTargets([
                {id:'off-hand',chain:'palmA',space:'model',position:[-.34,y+this.state.offHandY,.43],
                 orientation:[0,0,0,1],positionWeight:1,orientationWeight:0,offset:[0,0,0]},
                {id:'grip',chain:'palmB',space:'model',position:[.34,y,.43],
                 orientation:[0,0,0,1],positionWeight:1,orientationWeight:0,offset:[0,0,0]}
            ]);
        }
    }
    presentationUpdate() {
        if (this.side === 'A')
            world.setView({position:{x:0,y:1.35,z:4.5},rotation:{x:0,y:0,z:0,w:1}}, 42);
    }
    uiUpdate() {
        const hud = ui.get('lab');
        if (hud) hud.get(this.side).text = this.side + '    /    ' + this.props.label + '    ' + this.ammo;
    }
}
