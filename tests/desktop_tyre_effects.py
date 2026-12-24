"""Drive one stock chassis with direct wheel torque across the P1 slabs."""
import json
from pathlib import Path
import re
import sys

from desktop_surface_effects import prepare_emitters
import desktop_surface_profiles as profiles


def prepare(out, project, scene):
    prepare_emitters(out, project, scene)
    (out/'author.0.tyre').touch()
    stock = (profiles.ROOT/'projects/vehicle_v2_workshop/Scenes/workshop.judas').read_text()
    text = scene.read_text().replace('next-id 19', 'next-id 108')
    for key in [100, 101, 103, 105, 107]:
        obj = re.search(rf'^object {key} .*?^end\n', stock, re.M | re.S)[0]
        obj = re.sub(r'^  powertrain.graph .*\n', '', obj, flags=re.M)
        text += '\n'+obj.replace('position -14 1 12', 'position -4 1.6 8.25')
    scene.write_text(text)
    player = project.parent/'Assets/player.js'
    player.write_text(player.read_text().replace('import {physics,', 'import {entity,physics,').replace(
        'if(!this.entity.character.state.supported)return;', '''
  const wheel=entity(101).wheel.state, z=wheel.center.z;
  const torque=this.state.time<0.8?0:z>4.3?180:z>3.1?1200:0;
  for(const id of [101,103,105,107])entity(id).wheel.set({driveTorque:torque>180 && id>103?0:torque,brakeTorque:z<3.1?900:0});
  console.log('TYRE_FRAME '+JSON.stringify([this.state.time,wheel.contact,wheel.contactEntityId,
    wheel.surface,wheel.physicalMaterial,wheel.point,wheel.center,wheel.normalForce,wheel.angularVelocity,
    wheel.longitudinalSlip,wheel.lateralSlip,entity(16).particleStats.live,
    entity(17).particleStats.live,entity(18).particleStats.live,entity(105).wheel.state.surface]));
  if(!this.entity.character.state.supported)return;'''))


def configure(scene):
    props = dict(firstRoll={'entity':'16'}, secondRoll={'entity':'17'}, secondSkid={'entity':'18'},
                 spacing=0.35, traceEffects=True)
    text = scene.read_text()
    assert text.count('script.0.properties "{}"') == 2
    prefix, suffix = text.split('object 101 "', 1)
    suffix = suffix.replace('script.0.properties "{}"', 'script.0.properties '+json.dumps(json.dumps(props)))
    scene.write_text(prefix+'object 101 "'+suffix)


def frames(log):
    return [json.loads(s) for s in re.findall(r'TYRE_FRAME (\[.*?\])', log)]


def compare_disabled(scene, out, editor, play):
    original = scene.read_text()
    prefix, suffix = original.split('object 101 "', 1)
    for marker in ['0.play', '0.drive', '0.resident', '1.quit']:
        (out/('disabled.'+marker)).touch()
    try:
        scene.write_text(prefix+'object 101 "'+suffix.replace('script.0.enabled true','script.0.enabled false'))
        control = editor('disabled')
        assert 'finished 0' in control and 'diagnostics=0' in control and 'TYRE_EFFECT {' not in control
        actual, reference = frames(play), frames(control)
        assert len(actual) == len(reference) >= 450
        assert [f[:11] for f in actual] == [f[:11] for f in reference]
        print('Matching wheel physics for',len(actual),'ticks')
    finally:
        scene.write_text(original)


def check(log):
    rows, events = [], []
    for line in log.splitlines():
        if 'TYRE_FRAME [' in line:
            rows.append(json.loads(line.split('TYRE_FRAME ')[1]))
        if 'TYRE_EFFECT {' in line:
            event = json.loads(line.split('TYRE_EFFECT ')[1])
            row = rows[-1]
            assert row[1] and row[7]>0 and row[0]>.8 and event['played'] and event['burst'], (row,event)
            assert (event['body'],event['surface'],event['point']) == (row[2],row[3],row[5])
            assert (event['kind']=='skid') == (row[9]**2+row[10]**2>=4)
            events.append((event['kind'],event['surface'],event['cue']))
    print(events,flush=True)
    assert any(not r[1] for r in rows) and any(r[1] and .6<r[0]<.8 for r in rows)
    assert any(r[3]=='gravel' and r[14]=='wood' for r in rows)
    assert any(r[1] and r[2]=='15' for r in rows)
    ids = {r[0]:r[3] for r in map(json.loads,re.findall(r'SURFACE_PROBE (\[.*?\])',log))}
    for r in rows:
        assert r[3:5] == ([{'2':'wood','14':'gravel','15':None}[r[2]],ids[r[2]]] if r[1] else [None,None])
    assert set(events)=={('roll','wood','16'),('roll','gravel','17'),('skid','gravel','18')}
    assert all(any(r[i]>0 for r in rows) for i in (11,12,13))


if __name__ == '__main__':
    profiles.main(*(Path(arg).resolve() for arg in sys.argv[1:]), effects=sys.modules[__name__])
