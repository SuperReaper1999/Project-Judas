import {ui} from 'judas';

export default class MenuStatus {
    constructor() {
        this.state = {frames: 0, paused: 0, resumes: 0, fixed: 0, seconds: 0};
    }

    uiUpdate(dt) {
        this.state.frames = this.state.frames + 1;
        this.state.seconds = this.state.seconds + dt;
        const doc = ui.get('grove_pause');
        if (doc && doc.modal) {
            this.state.paused = this.state.paused + 1;
            doc.get('title').text = 'Delivery paused';
        }
    }

    onUI(event) {
        if (event.document === 'grove_pause' && event.type === 'click' && event.element === 'resume') {
            this.state.resumes = this.state.resumes + 1;
        }
    }

    fixedUpdate() {
        this.state.fixed = this.state.fixed + 1;
    }
}
