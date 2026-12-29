import {microphone, permissions, ui} from 'judas';

// Bind a HUD named meter with buttons "measure" and "stop", and label "level".
export default class Meter {
    start() {
        this.label = ui.get('meter').get('level');
        this.label.text = 'Tap Measure to use the microphone';
        this.active = false;
    }
    onUI(event) {
        if (event.document !== 'meter' || event.type !== 'click') return;
        if (event.element === 'stop') this.show(microphone.stop());
        if (event.element !== 'measure' || this.active) return;
        const grant = permissions.status('microphone');
        if (grant.state === 'granted') this.show(microphone.offer());
        else this.show(permissions.request('microphone'));
    }
    show(result) {
        this.active = result.state === 'confirming' || result.state === 'listening' || result.state === 'ready';
        if (result.state === 'ready') {
            const bars = Math.round(20 * Math.sqrt(result.rms));
            this.label.text = '|'.repeat(bars) + '.'.repeat(20 - bars);
        } else if (result.state === 'pending' || result.state === 'granted') {
            this.label.text = 'After allowing access tap Measure again';
        } else this.label.text = result.state;
    }
    uiUpdate() {
        if (this.active) this.show(microphone.read());
    }
    destroy() {
        if (this.active) microphone.stop();
    }
}
