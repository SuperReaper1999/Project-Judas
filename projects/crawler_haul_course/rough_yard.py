"""Make a disposable, loaded copy of the stock course. Supply a fresh directory."""
import argparse
from pathlib import Path
import shutil

# id, track centre, longitudinal centre, length, rise above local surface (metres)
BLOCKS = [
    (93, -.77, -1.42, .66, .065),
    (94,  .77, -5.50, .72, .075),
    (95, -.77, -6.43, .80, .080),
    (96,  .77, -10.70, .85, .080),
    (97, -.77, -11.65, .75, .070),
    (98,    0, -12.70, .10, .055),
]


def build(destination):
    source = Path(__file__).resolve().parent
    scene = (source / 'Scenes/yard.judas').read_text()
    if scene.count('body.mass 850\n') != 1 or 'next-id 93\n' not in scene:
        raise ValueError('Check base chassis mass and object IDs before regenerating')
    scene = scene.replace('body.mass 850\n', 'body.mass 1050\n').replace('next-id 93\n', 'next-id 102\n')
    beam = scene[scene.index('object 88 '):scene.index('object 89 ')]
    for ident, x, z, length, rise in BLOCKS:
        base = .06 if ident in (94, 95) else -.03
        width = .55 if x else 2.4
        slab = beam.replace('88 "Front span beam"', f'{ident} "Rough lane {ident}"')
        slab = slab.replace('4 .015 .025', f'{width} {rise/2:g} {length/2:g}')
        slab = slab.replace('0 -.015 -0.37', f'{x} {base + rise/2:g} {z}')
        if x:
            slab = slab.replace('.76 .54 .17', '.36 .32 .28')
        scene += '\n' + slab.rstrip() + '\n'

    # Secured mass belongs to the chassis. These children only show the bag and straps.
    for ident, name, half, position, color in [
        (99, 'Secured gravel 200 kg', '.47 .135 .50', '0 .375 -.215', '.64 .59 .49'),
        (100, 'Left webbing', '.038 .006 .51', '-.30 .514 -.215', '.94 .31 .04'),
        (101, 'Right webbing', '.038 .006 .51', '.30 .514 -.215', '.94 .31 .04'),
    ]:
        scene += f'''
object {ident} "{name}"
  parent 3
  render box
  render.half-extents {half}
  render.color {color}
  render.radius .5
  render.alpha 1
  render.secondary-color .8 .8 .8
  render.secondary-alpha 1
  render.mesh-asset ""
  render.texture-asset ""
  position {position}
  rotation 1 0 0 0
  scale 1 1 1
end
'''
    destination.mkdir(parents=True)
    shutil.copytree(source / 'Assets', destination / 'Assets')
    (destination / 'Scenes').mkdir()
    (destination / 'Scenes/yard.judas').write_text(scene)
    project = (source / 'Crawler_Haul_Course.judasproj').read_text()
    (destination / 'Rough.judasproj').write_text(project.replace('Crawler Haul Course', 'Rough Gravel Yard'))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('destination', type=Path)
    build(parser.parse_args().destination)
