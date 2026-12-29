import {permissions, photo, ui} from 'judas';

// Bind to a document "palette" with an enable button, a capture button
// and a panel "swatch". Granting permission alone never opens the camera.
export default class PhotoSwatch {
    onUI(e) {
        if (e.document !== 'palette' || e.type !== 'click' || this.waiting) return;
        if (e.element === 'enable') permissions.request('camera');
        if (e.element === 'capture') this.waiting = photo.capture().state === 'pending';
    }
    uiUpdate() {
        if (!this.waiting) return;
        const result = photo.read();
        if (result.state === 'pending' || result.state === 'inactive') return;
        this.waiting = false;
        if (result.state !== 'ready') return;
        const pixel = result.rgb[8 * result.width + 8];
        ui.get('palette').get('swatch').configure({background: {
            r: (pixel >> 16) / 255, g: ((pixel >> 8) & 255) / 255, b: (pixel & 255) / 255, a: 1
        }});
    }
}
