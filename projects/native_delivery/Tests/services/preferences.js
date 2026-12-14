import Original, {properties} from './subject.js';
import {settings,ui,console} from 'judas';
export {properties};

// The deterministic frame harness deliberately has no preferences store.
// Run this menu in normal desktop sessions, with a disposable XDG_DATA_HOME.
// The launcher pins Vulkan. A separate launch of its exported binary without
// that override is the only one that can exercise an actual backend switch.
export default class extends Original {
    uiUpdate() {
        try {
            this.tick = (this.tick || 0) + 1;
            const current = settings.read();
            if (!current.backendLocked) {
                if (this.tick === 1) {
                    this.original = current.activeBackend;
                    this.other = this.original === 'vulkan' ? 'opengl' : 'vulkan';
                    this.switching = [settings.switchBackend(this.other)];
                }
                if (this.tick === 3 || this.tick === 5) {
                    console.log('SERVICE '+JSON.stringify({original:this.original,other:this.other,
                        active:current.activeBackend,transition:current.backendTransition,
                        error:current.backendError,accepted:this.switching}));
                    if (this.tick === 3) this.switching.push(settings.switchBackend(this.original));
                    else ui.quit();
                }
                return;
            }
            if (this.tick === 1) {
                const game = settings.readGame();
                this.reload = game.check?.name === 'Save 🐧';
                const errors = [];
                for (const op of [()=>settings.applyVideo({fpsCap:1}),()=>settings.applyQuality('missing'),
                    ()=>settings.previewDisplay({width:0,height:0,fullscreen:false}),
                    ()=>settings.confirmDisplay(),()=>settings.revertDisplay(),()=>settings.switchBackend('missing')]) {
                    try { op(); errors.push('accepted'); } catch(e) { errors.push(e.name); }
                }
                console.log('SERVICE '+JSON.stringify({reload:this.reload,game,errors,cap:current.fpsCap,
                    desktop:current.desktop,persistent:current.persistent,backend:current.activeBackend}));
                if (this.reload) {
                    game.check.n = 0;
                    this.accepted = [settings.resetSaved()];
                } else {
                    const values = {check:{name:'Save 🐧',n:13},bindings:[true,null,'right']};
                    this.accepted = [settings.setGame(values),settings.applyVideo({fpsCap:72}),
                        settings.applyQuality('medium')];
                    values.check.n = 1;
                }
                this.original = [current.width,current.height];
                this.displays = [settings.previewDisplay({width:1024,height:576,fullscreen:false})];
            }
            if (this.tick === 3 || this.tick === 7) {
                this.displays.push([current.width,current.height,current.displayPreview,current.displayPending],
                    this.tick === 3 ? settings.revertDisplay() : settings.confirmDisplay());
            }
            if (this.tick === 5) {
                this.displays.push(this.original[0]===current.width && this.original[1]===current.height,
                    current.displayPreview,settings.previewDisplay({width:960,height:540,fullscreen:false}));
            }
            if (this.tick === 9) {
                if (!this.reload) this.accepted.push(settings.save());
                const video = settings.read();
                console.log('SERVICE '+JSON.stringify({accepted:this.accepted,check:settings.readGame().check,
                    cap:video.fpsCap,preset:video.quality.preset,error:video.qualityError,
                    displays:this.displays,confirmed:[video.width,video.height,video.displayPreview,video.displayError]}));
                ui.quit();
            }
        } catch (e) {
            console.log('PREFERENCE FAILURE '+e.name+' '+e.message);
            ui.quit();
        }
    }
}
