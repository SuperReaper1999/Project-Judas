import {console} from 'judas';

export default class {
    /** @param {import('judas').AttachmentFailureEvent} event */
    onAttachmentFailure(event) {
        console.log('Service cover mount event ' + JSON.stringify(event.attachments));
    }
}
