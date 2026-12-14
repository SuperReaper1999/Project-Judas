import Workshop,{properties} from './subject.js';
import {network,ui,console} from 'judas';
export {properties};

export default class extends Workshop {
    start() {
        this.server = network.launch.mode === 'host';
        this.tick = 0;
        const address = '127.0.0.1';
        if (this.server) {
            network.host({address,port:network.launch.port,maxPeers:1,controls:['move_x','move_y','interact']});
            this.refreshMode();
        } else {
            const accepted = network.join({address,port:PORT_FROM_TEST,name:'Workshop operator'});
            console.log('SERVICE '+JSON.stringify({accepted}));
        }
    }
    fixedUpdate() {
        if (!this.server) return;
        if (!this.listening && network.status === 'listening') {
            this.listening = true;
            console.log('LOOPBACK ready');
        }
        const peer = network.peers.find(p=>p.id!=='host' && p.connected);
        if (this.ack) {
            if (!peer) ui.quit();
            return;
        }
        if (!peer) return;
        const intent = network.input(peer.id);
        if (intent.move_x !== .75 || intent.move_y !== -.5) return;
        this.records.get('200').state = {ack:[intent.move_x,intent.move_y]};
        this.ack = true;
        console.log('LOOPBACK received');
    }
    update(dt) {
        if (this.server || dt === 0) return;
        if (++this.tick === 48) {
            const errors = [];
            for (const run of [()=>network.sendInput({unknown:1}),
                    ()=>network.setInterest({x:0,y:0,z:0},0)]) {
                try { errors.push(run()); } catch(e) { errors.push(e.name); }
            }
            const interest = network.setInterest({x:0,y:0,z:0},250);
            const sent = network.sendInput({move_x:.75,move_y:-.5});
            console.log('SERVICE '+JSON.stringify({errors,interest,sent,mode:network.mode,status:network.status}));
        }
        if (this.tick === 121) {
            const records = network.entities, entry = records.find(e=>e.entity.id==='200');
            const errors = [];
            for (const change of [()=>entry.owner=network.peerId,()=>entry.state={ack:[]},()=>entry.forget()]) {
                try { change(); errors.push('accepted'); } catch(e) { errors.push(e.name); }
            }
            const state = entry.state, owner = entry.owner;
            network.close();
            console.log('SERVICE '+JSON.stringify({errors,count:records.length,state,owner,
                stale:!entry.valid,mode:network.mode}));
        }
    }
    uiUpdate() {}
    presentationUpdate() {}
}
