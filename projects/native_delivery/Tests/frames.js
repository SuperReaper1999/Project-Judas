// Encode each clock in the observed view. Read a render-frame input edge
// independently of the number of physics steps in that frame.
import {input,world} from 'judas';
export default class {
    constructor({entity}) {
        this.entity = entity;
        this.state = {frames:0, presses:0, ticks:0, draws:0, seconds:0, reverse:false, moving:false};
    }
    update(dt) {
        this.state.frames += 1;
        this.state.seconds += dt;
        if (input.pressed('jump')) {
            this.state.presses += 1;
            this.state.reverse = !this.state.reverse;
        }
    }
    fixedUpdate() {
        this.state.ticks += 1;
        this.state.moving = this.state.ticks < 100 && !this.state.reverse;
        this.entity.velocity = {x:this.state.moving ? 1 : -1,y:0,z:0};
    }
    presentationUpdate() {
        this.state.draws += 1;
        const pose = this.entity.presentedTransform;
        world.setView({
            position:{
                x:pose.position.x,
                y:this.state.frames + 100*this.state.presses + this.state.seconds,
                z:this.state.draws + 100*this.state.ticks
            },
            rotation:pose.rotation
        },60,{projection:'orthographic',height:10,near:.01,far:5000});
    }
    destroy() { world.clearView(); }
}
