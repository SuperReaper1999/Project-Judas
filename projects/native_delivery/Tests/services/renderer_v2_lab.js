import Gallery,{properties} from './subject.js';
import {world,players,input,console} from 'judas';
export {properties};

export default class extends Gallery {
    update(dt) {
        super.update(dt);
        const tick = this.tick = (this.tick || 0)+1;
        if (tick === 2) {
            const a = world.entity('100'), b = world.entity('101');
            const m = a.material();
            const other = b.material().state.roughness, before = m.state;
            const errors = [];
            for (const edit of [()=>m.set({metallic:.1,roughness:3}),()=>a.material(65).state]) {
                try { errors.push(edit()); } catch(e) { errors.push(e.name); }
            }
            const unchanged = before.metallic === m.state.metallic;
            a.rendererVisible = false;
            const hidden = !a.rendererVisible;
            a.rendererVisible = true;
            const asset = '2d65630932cf3dbfa4ccca5b426c4ad4';
            const changes = [m.assign(asset),m.set({roughness:.25}),m.state.asset===asset,
                m.state.roughness,m.state.overridden,b.material().state.roughness===other,
                m.clearOverrides(),m.state.asset===before.asset,m.state.roughness===before.roughness];
            console.log('SERVICE '+JSON.stringify({errors,unchanged,hidden,visible:a.rendererVisible,changes}));
        } else if (tick === 10) {
            this.first = this.views[0];
            const errors = [];
            try { errors.push(this.first.setInputMap([{name:'broken',axis:true,bindings:[{}]}])); }
            catch(e) { errors.push(e.name); }
            const mapped = this.first.setInputMap([{name:'zoom',axis:true,
                bindings:[{control:'key:W',scale:1,deadzone:0}]}]);
            const screens = this.views.map(p=>{
                const point = p.project({x:0,y:1,z:0});
                return {point,ray:p.ray(),viewport:p.viewport};
            });
            console.log('SERVICE '+JSON.stringify({errors,mapped,screens}));
        } else if (tick === 21) {
            const ray = world.unproject({x:.5,y:.5});
            const pointer = input.pointer;
            const captures = [input.pointerCapture];
            input.pointerCapture = true;
            captures.push(input.pointerCapture);
            try { input.pointerCapture = 'off'; captures.push('accepted'); }
            catch (e) { captures.push(e.name); }
            captures.push(input.pointerCapture);
            input.pointerCapture = false;
            console.log('SERVICE '+JSON.stringify({left:players.list.length,stale:!this.first.valid,
                pointer:!!pointer,captures,captured:input.pointerCapture,view:world.viewRay,ray}));
        }
    }
}
