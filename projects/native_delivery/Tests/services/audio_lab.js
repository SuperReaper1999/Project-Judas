import Original from './subject.js';
import {audio,console} from 'judas';

function reject(fn) {
    try { fn(); } catch (e) { return e.name; }
    return 'accepted';
}

export default class extends Original {
    fixedUpdate(dt) {
        super.fixedUpdate(dt);
        this.step = (this.step || 0) + 1;
        if (this.step !== 28) return;
        const tone = this.tone, group = audio.group('effects');
        // The decoder clock and device counters are deliberately not game state.
        const invalid = [
            reject(()=>audio.setGroup('effects',{gain:NaN})),
            reject(()=>tone.setAudio({loop:3})),
            reject(()=>tone.seekAudio(-1)),
            reject(()=>tone.setAudioVelocity({x:NaN,y:0,z:0})),
            reject(()=>tone.setAudioEnabled(1)),
            reject(()=>tone.playAudioOneShot(42))
        ];
        const loop = tone.audio.loop;
        const routing = [
            audio.group('missing-group') === null, audio.setGroup('effects',{gain:.5,paused:true}),
            audio.group('effects').gain, audio.group('effects').paused, audio.setGroup('effects',group),
            tone.setAudio({loop:!loop}), tone.audio.loop !== loop, tone.setAudio({loop}),
            tone.setAudioVelocity({x:1,y:0,z:-2}), tone.setAudioVelocity(null)
        ];
        const playback = [
            tone.stopAudio(), !tone.audio.requested, tone.playAudio(), tone.audio.requested,
            tone.pauseAudio(), tone.resumeAudio(), tone.seekAudio(.1), this.click.playAudioOneShot(),
            tone.setAudioEnabled(false), !tone.audio.enabled, tone.setAudioEnabled(true), tone.audio.enabled
        ];
        console.log('SERVICE '+JSON.stringify({invalid,routing,playback,doppler:this.doppler,door:this.open}));
    }
}
