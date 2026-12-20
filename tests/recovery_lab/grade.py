"""Rotate the floor and prone performer together, leaving gravity vertical."""
from pathlib import Path
import math
import sys

source, dest, heading = sys.argv[1:]
angle = math.radians(5)
axis = {'normal': (0, 0), 'uphill': (1, 0), 'downhill': (-1, 0), 'across': (0, 1)}
x, z = axis[heading]
scene = Path(source).read_text()
if x or z:
    s = math.sin(angle / 2)
    for y in ('-0.3', '-0.845'):
        old = f'position 0 {y} 0\n  rotation 1 0 0 0'
        assert scene.count(old) == 1
        v = float(y) * math.sin(angle)
        scene = scene.replace(old, f'position {-z*v} {float(y)*math.cos(angle)} {x*v}\n'
                              f'  rotation {math.cos(angle/2)} {x*s} 0 {z*s}')
Path(dest).write_text(scene)
