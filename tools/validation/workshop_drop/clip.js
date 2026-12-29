import {console} from 'judas';

export default class {
    onAttachmentFailure(event) {
        console.log('Slip event ' + JSON.stringify(event.attachments));
    }
}
