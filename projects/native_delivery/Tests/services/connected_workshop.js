import Original, {properties} from './subject.js';
import {world,network,console} from 'judas';
export {properties};

// Host-only proof. Bind an ephemeral loopback port, never a public listener.
export default class extends Original {
    fixedUpdate(dt) {
        this.tick = (this.tick || 0) + 1;
        if (this.tick === 2) {
            const errors = [];
            for (const f of [()=>network.join({address:'127.0.0.1',port:0}),
                ()=>network.host({address:'127.0.0.1',port:0,maxPeers:99}),
                ()=>network.sendInput({move_x:1}),()=>network.setInterest({x:0,y:0,z:0},1)]) {
                try { errors.push(f()); } catch(e) { errors.push(e.name); }
            }
            const accepted = network.host({address:'127.0.0.1',port:0,name:'Test host',
                maxPeers:1,controls:['move_x','move_y','interact']});
            console.log('SERVICE '+JSON.stringify({errors,accepted}));
        }
        super.fixedUpdate(dt);
        if (this.tick === 12) {
            const entry = this.records.get('200');
            const errors = [];
            for (const f of [()=>entry.owner='missing',()=>entry.state={huge:'x'.repeat(1025)}]) {
                try { f(); } catch(e) { errors.push(e.name); }
            }
            entry.owner = '';
            const copy = {delivered:false,progress:[1,2,3]};
            entry.state = copy;
            copy.progress[0] = 99;
            const returned = entry.state;
            returned.progress[1] = 98;
            console.log('SERVICE '+JSON.stringify({mode:network.mode,port:network.port>0,
                errors,peers:network.peers.map(p=>p.id),cargo:network.entities.length,
                input:network.input('missing'),id:entry.entity.id,owner:entry.owner,state:entry.state}));
            entry.owner = 'host';
            const retired = entry.forget();
            const next = network.replicate(world.entity('200'),{owner:'host',state:{delivered:false}});
            this.records.set('200',next);
            console.log('SERVICE '+JSON.stringify({retired,stale:!entry.valid,valid:next.valid,owner:next.owner}));
        } else if (this.tick === 20) {
            const entry = this.records.get('200');
            network.close();
            console.log('SERVICE '+JSON.stringify({mode:network.mode,stale:!entry.valid,
                physical:world.entity('200').valid,records:network.entities.length}));
        }
    }
}
