"""Check an open coast next to a driven and a quiet closed tank in the desktop Workshop."""
import json
from pathlib import Path
import re
import shutil
import sys

from test_water_exchange import ROOT, main


def prepare(out):
    game = out / 'game'
    shutil.copytree(ROOT / 'projects/water_v2_workshop', game)
    scene = game / 'Scenes/pool.judas'
    source = scene.read_text()

    def block(i):
        return re.search(rf'^object {i} .*?^end\n', source, re.M | re.S)[0]

    pool, cube = block(2), block(21)

    def basin(i, z, level, shore=False):
        # On the coast only, start with a short wet strip beside the -X edge.
        seed = '\n fluid-volume.shore 2 0 0 1.5 0 1.5 2 0 2' if shore else ''
        return (pool.replace('object 2 ', f'object {i} ').replace('position 0 0 0', f'position 0 0 {z}')
                .replace('spacing 0.4', 'spacing 0.5').replace('30 10 20', '16 6 4')
                .replace('fill-height 2', f'fill-height {level}{seed}'))

    def body(i, xyz):
        return (cube.replace('object 21 ', f'object {i} ').replace('position -2 2.4 1', f'position {xyz}')
                .replace('mass 256', 'mass 32').replace('0.4 0.4 0.4', '0.2 0.2 0.2'))

    kept = re.sub(r'^object (\d+) .*?^end\n', lambda m: m[0] if int(m[1]) <= 11 or int(m[1]) == 64 else '',
                  source, flags=re.M | re.S)
    tanks = basin(2, -2.5, 1.5) + basin(25, 0, 1.5) + basin(26, 2.5, .5, True)
    floats = body(21, '1.75 1.5 -2.5') + body(22, '1.75 1.5 0') + body(23, '-2.75 0.5 2.5')
    scene.write_text(kept.replace(pool, tanks + floats))
    player = game / 'Assets/scripts/player.js'
    s = player.read_text().replace('import {input,', 'import {console,input,')
    # The normal HUD reports only the first pool. Keep all three water bodies
    # and the dry beach visible simultaneously from a fixed observation point.
    s = s.replace("this.hud.get('hud').visible=true", "this.hud.get('hud').visible=false")
    s = s.replace("world.setView({position:add(pose.position,rotate(pose.rotation,{x:0,y:.65,z:0})),rotation},70);",
                  "world.setView({position:{x:0,y:8.5,z:3.5},rotation:axis({x:1,y:0,z:0},-1.18)},54);")
    assert 'y:8.5,z:3.5' in s and "get('hud').visible=false" in s
    probe = '''fixedUpdate(dt){
  const tick=this.state.tick=(this.state.tick??0)+1;
  const driven=world.entity('2').gridWater, control=world.entity('25').gridWater, coast=world.entity('26').gridWater;
  if(tick===1 && (driven.setSeaLevel(1)!==false || !coast.setSeaLevel(1)))throw Error('reservoir target');
  if(tick===181 && !coast.setSeaLevel(.2))throw Error('recession');
  const phase=this.state.phase??0;
  driven.driveWave({x:-3.25,y:1,z:-2.5},{x:15000,y:0,z:0},1,phase,dt,.8);
  this.state.phase=(phase+dt)%1;
  if(tick%5===0){
    const a=driven.state,b=control.state,c=coast.state;
    if(a.paused||b.paused||c.paused||!c.seaLevelControlled||a.seaLevel!==null||b.seaLevel!==null)throw Error('water state');
    const y=id=>world.entity(id).transform.position.y;
    const wet=(x,z,y)=>world.fluidSample({x,y,z},{x:0,y:1,z:0},.4,.1,{x:1,y:0,z:0}).immersion;
    console.log('TIDE '+JSON.stringify([tick,phase,c.seaLevel,c.quantity,c.initialQuantity,c.addedQuantity,c.removedQuantity,
       y('23'),wet(-1.25,2.5,.4),a.quantity-a.initialQuantity,b.quantity-b.initialQuantity,y('21')-y('22'),wet(1.75,-2.5,1.5)-wet(1.75,0,1.5)]));
  }
  '''
    player.write_text(s.replace('fixedUpdate(dt){', probe))
    return game / 'water_v2_workshop.judasproj'


def verify(log, cold=False):
    rows = {v[0]: v for v in map(json.loads, re.findall(r'TIDE (\[[^\n]+?\])', log))}
    assert rows and 'Grid water paused' not in log, log[-470:]
    for tick, row in rows.items():
        _, phase, target, quantity, initial, added, removed, _, _, driven_delta, quiet_delta, _, _ = row
        assert 0 <= phase < 1
        assert abs(target - (1 if tick <= 180 else .2)) < 1e-6
        assert abs(quantity - initial - added + removed) < 1e-5, row
        assert max(abs(driven_delta), abs(quiet_delta)) < 1e-6, row
    # The initially dry point wets, then loses immersion as the reservoir drops.
    high, low = rows[180], rows[360]
    assert high[3] > high[4] and low[3] < high[3]
    assert low[6] > 0 and low[5] > 0 and high[8] > low[8]
    if not cold:
        assert rows[5][8] < high[8]
        assert max(abs(r[7] - rows[5][7]) for r in rows.values()) > .05
        assert max(abs(r[11]) for r in rows.values()) > .02  # driven vs quiet float
        assert max(abs(r[12]) for r in rows.values()) > .01  # driven vs quiet immersion
    print('coast inflow/outflow', low[5:7], 'immersion at high/low target', high[8], low[8], flush=True)
    return rows


if __name__ == '__main__':
    main(*(Path(s).resolve() for s in sys.argv[1:]), prepare=prepare, verify=verify, cold_1080=True)
