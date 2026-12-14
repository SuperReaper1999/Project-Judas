import Original from './subject.js';
import {world,console,saves,scenes,session,scripts} from 'judas';

export default class extends Original {
    start() {
        const previous = session.get('travel') ?? {visits:0};
        this.visit = previous.visits + 1;
        previous.visits = this.visit;
        session.set('travel',previous);
        previous.visits = 999;
        const player = world.entity('1'), key = saves.reference(player);
        const ids = [saves.resolve(key)?.id,saves.resolve('entity:missing')?.id ?? null];
        console.log('SERVICE '+JSON.stringify({visit:this.visit,scene:scenes.current,registered:scenes.registered,
            key,ids,kind:player.body2D.kind,stars:session.get('stars')??0,copy:session.get('travel').visits}));
    }
    fixedUpdate() {
        this.tick = (this.tick || 0) + 1;
        if (this.visit === 1 && this.tick === 4) {
            const grid = world.entity('197');
            const edits = [];
            try { edits.push(grid.setTile('scenery',0,5,'tile-1',{flipX:1})); }
            catch(e) { edits.push(e.name); }
            edits.push(grid.setTile('scenery',0,5,'tile-1',{flipX:true}),grid.setTile('scenery',0,5,null));
            console.log('SERVICE '+JSON.stringify({edits}));
        }
        if (this.visit === 2 && this.tick === 43) {
            const saved = saves.status(this.state.request);
            console.log('SERVICE '+JSON.stringify({star:world.entity('756').renderVisible,stars:session.get('stars'),
                slot:saves.exists('tilemap'),result:saved?.state,cancel:saves.cancel(this.state.request)}));
        }
        if (this.visit === 3 && this.tick === 4) {
            session.delete('travel');
            console.log('SERVICE '+JSON.stringify({missing:session.get('travel')==null,
                stars:session.get('stars'),faults:scripts.faults().length}));
        }
    }
}
