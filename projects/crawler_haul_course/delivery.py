"""Generate a separate game exercise from the existing Rough Gravel Yard."""
import argparse
from pathlib import Path
from rough_yard import build

# Read-only presentation. The stock input, drive, brake and save logic stays intact.
GUIDE = """const p = this.entity.transform.position;
            const v = this.entity.velocity;
            const stopped = v.x*v.x + v.y*v.y + v.z*v.z < .03*.03 && loaded >= 4;
            const inside = Math.abs(p.x-3) <= 1 && Math.abs(p.z+34.5) <= 1;
            let cue = 'W straight over slabs. No pivot.';
            if (p.z < -14) cue = 'W straight to yellow';
            if (p.z < -20.4) cue = 'W + D right to white';
            if (p.z < -25.55) cue = 'W straight to blue';
            if (p.z < -28.9) cue = 'W + A left into green bay';
            if (p.z < -33.8) cue = 'Space brake in green bay';
            if (inside && stopped) cue = 'On target. S reverse past green.';
            if (p.z < -36) cue = 'Edge! Brake, then reverse.';
            if (p.z < -31 && Math.abs(p.x-3) > 1) cue = p.x < 2 ? 'Bay right. Steer with W + D' : 'Bay left. Steer with W + A';
            if (p.z < -30 && v.z > .1) cue = p.z < -31.5 ? 'S reverse past green' : 'Clear of bay. Space brake';
            if (this.state.independentLevers) cue = 'M for drive controls';
            panel.get('telemetry').text = '200 kg   /   ' + cue + '\\n' +"""


def generate(out):
    build(out)
    project = out/'Rough.judasproj'
    text = project.read_text().replace('Rough Gravel Yard', 'Gravel Delivery')
    project.rename(out/'Delivery.judasproj')
    (out/'Delivery.judasproj').write_text(text.replace('startup-scene',
        'save-identity "fb31e3058bf69590d642fda29281082fe81bc427c70fb5b38b13fb13c6e74785"\nstartup-scene'))
    script = out/'Assets/Scripts/levers.js'
    original = script.read_text()
    title = r"panel.get('telemetry').text = 'HAUL COURSE   /   Crossbars · 3% grade · loading pad\n' +"
    if original.count(title) != 1:
        raise ValueError('Check the haul HUD before generating')
    # Look down into the skip and keep the approach markers in view.
    script.write_text(original.replace(title, GUIDE).replace(
        'yaw = .65, pitch = -.4', 'yaw = .18, pitch = -.70'))

    scene = out/'Scenes/yard.judas'
    source = scene.read_text().replace('Crawler Haul Course', 'Gravel Delivery')
    green = '.1 .95 .35'
    marks = [
        ('Right', 0, -20.4, 3, .14, '1 .7 .03'),
        ('Straight', 0, -25.55, 3, .14, '1 1 1'),
        ('Left', 2, -28.9, 3, .14, '.04 .45 1'),
        ('Bay left', .75, -34.5, .1, 2.5, green),
        ('Bay right', 5.25, -34.5, .1, 2.5, green),
        ('Bay stop', 3, -37, 2.35, .1, green),
        ('Apron edge', 3, -37.75, 8, .15, '1 .12 .04'),
    ]
    if source.count('next-id 102\n') != 1:
        raise ValueError('Unexpected rough yard IDs')
    source = source.replace('next-id 102\n', f'next-id {102+len(marks)}\n')
    for i, (name, x, z, dx, dz, colour) in enumerate(marks, 102):
        source += f'''
object {i} "{name}"
  render box
  render.half-extents {dx} .002 {dz}
  render.color {colour}
  render.radius .5
  render.alpha 1
  render.secondary-color .8 .8 .8
  render.secondary-alpha 1
  render.mesh-asset ""
  render.texture-asset ""
  position {x} -.026 {z}
  rotation 1 0 0 0
  scale 1 1 1
end
'''
    scene.write_text(source)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('destination', type=Path)
    generate(parser.parse_args().destination)
