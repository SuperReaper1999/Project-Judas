import Original, {properties} from './subject.js';
import {console,engine,input,localization,mods,profiler,settings,time,ui,world} from 'judas';
export {properties};

export default class extends Original {
    uiUpdate(dt) {
        super.uiUpdate(dt);
        this.tick = (this.tick || 0) + 1;
        if (this.tick === 2) {
            const camera = this.camera;
            const errors = [];
            for (const fn of [
                ()=>camera.setCameraProjection({near:2,far:1}),
                ()=>camera.setCameraTargetSize(0,0),
                ()=>input.stickSamples('left',-1),
                ()=>localization.number(NaN),
                ()=>localization.setLocale('bad_locale?!'),
                ()=>profiler.scope('throw',()=>{throw new RangeError('probe');})
            ]) {
                try { fn(); errors.push('accepted'); } catch(e) { errors.push(e.name); }
            }
            const old = camera.camera;
            const edits = [camera.setCameraEnabled(false),!camera.camera.enabled,camera.setCameraEnabled(true),
                camera.setCameraProjection({near:.25,far:14}),camera.setCameraTargetSize(256,320),
                camera.setCameraPresentation({shadows:!old.shadows})];
            const exposure = world.appearance.exposure;
            const lighting = [world.setAppearance({exposure:1.5}),world.appearance.exposure,
                world.resetAppearance(),world.appearance.exposure === exposure];
            let calls = 0;
            const value = profiler.scope('after',()=>{++calls;return this.state.health;});
            const app = engine.buildInfo;
            console.log('SERVICE '+JSON.stringify({errors,edits,lighting,calls,value,
                engine:[app.schema,app.version,app.platform],mods:mods.active.length,
                settings:[settings.read()===null,settings.readGame()===null],
                time:[time.fixed,Number.isFinite(time.elapsed),Number.isFinite(time.delta)],
                bindings:[input.getBindings().length,input.setBindings(null)],
                input:[input.stick('left'),input.stickDelta('left'),input.stickSamples('left').samples.length,
                    input.vector('unmapped'),input.touches.length,input.tilt,input.canRumble.phone],
                locale:[localization.locale,localization.direction,localization.number(125.25,{grouping:false}),
                    localization.format('parity.missing')]}));
        }
        if (this.tick === 12) {
            const c = this.camera.camera;
            this.state.selected = 'bag1';
            this.use();
            const temp = ui.load('ad4c4a092171fbdb0ed05b78312519d1','preview-copy');
            const separate = ui.get('preview-copy') !== null;
            temp.unload();
            const cleanup = [separate,ui.get('preview-copy')===null,ui.get('satchel')!==null];
            const locale = [localization.setLocale('de'),localization.format('range.resume')];
            localization.reload();
            locale.push(localization.locale,localization.format('range.resume'),
                localization.setLocale('en'),localization.format('range.resume'));
            const devices = [];
            for (const operation of [
                ()=>input.rumble({seconds:0}),()=>input.setTiltEnabled(1),()=>input.setTiltEnabled(false),
                ()=>input.rumble({device:'phone',low:0,high:0,seconds:.01}),()=>input.stopRumble()
            ]) {
                try { devices.push(operation() ?? 'void'); } catch(e) { devices.push(e.name); }
            }
            console.log('SERVICE '+JSON.stringify({enabled:c.enabled,range:[c.near,c.far],size:[c.width,c.height],
                health:this.state.health,items:this.state.bag[1].n,cleanup,locale,devices}));
        }
    }
}
