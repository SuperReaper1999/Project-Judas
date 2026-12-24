"""Motor effects integration using three existing repository SFX as test placeholders."""
import json
from pathlib import Path
import re
import shutil
import sys

import desktop_surface_profiles as profiles


def prepare_emitters(out, project, scene):
    (out/'author.0.effects').touch()
    assets = project.parent/'Assets'
    text = scene.read_text().replace('next-id 16', 'next-id 19')
    text = text.replace('  scripts 1', '  audio-listener\n  listener.enabled true\n  listener.follow-view true\n  scripts 1')
    for i, path in enumerate(('core_scramble/Assets/audio/bump.wav', 'audio_lab/Assets/audio/pulse.wav',
                              'core_scramble/Assets/audio/goal.wav'), 16):
        clip = profiles.ROOT/'projects'/path
        meta = Path(str(clip)+'.judasmeta')
        shutil.copy2(clip, assets)
        shutil.copy2(meta, assets)
        key = re.search('id "([^"]+)"', meta.read_text())[1]
        text += f'''
object {i} "Cue {i}"
  position 0 0 0
  rotation 1 0 0 0
  scale 1 1 1
  audio-emitter
  audio.asset "{key}"
  audio.enabled true
  audio.play-on-start false
  audio.loop false
  audio.spatial true
  audio.volume 0.2
  audio.pitch 1
  audio.reference-distance 1
  audio.maximum-distance 30
  audio.rolloff 1
  audio.attenuation none
  audio.group "master"
  particle-emitter
  particle.enabled true
  particle.loop false
  particle.local-space false
  particle.gravity false
  particle.rate 0
  particle.lifetime 0.1
  particle.size 0.1
  particle.end-size 0.2
  particle.burst 0
  particle.capacity 32
  particle.spread 0.05 0 0.05
  particle.velocity 0 1 0
  particle.variation 0.1 0 0.1
  particle.acceleration 0 0 0
  particle.texture ""
  particle.color 0.7 0.6 0.4
  particle.alpha 0.6
  particle.end-color 0.7 0.6 0.4
  particle.end-alpha 0
  particle.seed 75
end
'''
    scene.write_text(text)


def prepare(out, project, scene):
    prepare_emitters(out, project, scene)
    assets = project.parent/'Assets'
    motor = assets/'motor.js'
    motor.write_text(motor.read_text().replace('(pose.position.z>1?1:0)',
        '(this.state.time>0.25 && pose.position.z>(this.state.time<2?4:1)?1:0)').replace(
        "input.pressed('jump')", '(this.state.time>=0.85 && this.state.time<0.86)'))
    player = assets/'player.js'
    player.write_text(player.read_text().replace('import {physics,', 'import {entity,physics,').replace(
        'if(!this.entity.character.state.supported)return;', '''
  const s=this.entity.character.state;
  console.log('MOTOR_FRAME '+JSON.stringify([this.state.time,s.supported,s.actualDisplacement.z,
    entity(16).particleStats.live,entity(17).particleStats.live,entity(18).particleStats.live]));
  if(!s.supported)return;'''))


def configure(scene):
    props = dict(firstStep={'entity':'16'}, secondStep={'entity':'17'}, secondLanding={'entity':'18'},
                 stride=0.55, traceEffects=True)
    text = scene.read_text()
    assert 'script.1.properties "{}"' in text
    scene.write_text(text.replace('script.1.properties "{}"', 'script.1.properties '+json.dumps(json.dumps(props))))


def check(log):
    frames, events = [], []
    for line in log.splitlines():
        if 'MOTOR_FRAME [' in line:
            frames.append(json.loads(line.split('MOTOR_FRAME ')[1]))
        if 'SURFACE_EFFECT {' in line:
            event = json.loads(line.split('SURFACE_EFFECT ')[1])
            assert frames[-1][1] and event['played'] and event['burst'], (frames[-1], event)
            assert abs(event['point']['y']) < .001, event
            if event['kind'] == 'step':
                assert frames[-1][2] < -.001
            events.append((event['kind'], event['surface'], event['body'], event['cue']))
    assert frames[-1][0] > 2.9 and abs(frames[-1][2]) < .001
    assert sum(not frame[1] for frame in frames if frame[0] > .5) > 30
    wood = ('step', 'wood', '2', '16')
    gravel = ('step', 'gravel', '14', '17')
    assert events == [wood, gravel, gravel, ('land', 'gravel', '14', '18'), gravel], events
    assert [max(row[i] for row in frames) for i in (3,4,5)] == [8,8,16]
    assert not any(any(row[3:]) for row in frames if row[0]<.25 or row[0]>2.9)
    print(events, flush=True)


if __name__ == '__main__':
    profiles.main(*(Path(arg).resolve() for arg in sys.argv[1:]), effects=sys.modules[__name__])
