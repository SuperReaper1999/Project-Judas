"""Bake ambient visibility from a tileable linear height field for Judas PBR."""
import argparse
import math
from pathlib import Path

import numpy as np
from PIL import Image


def visibility(height, width, length, depth, repeat=True):
    """Integrate visible projected hemisphere over sixteen horizon directions."""
    rows, cols = height.shape
    result = np.zeros_like(height, dtype=np.float32)
    dx, dy = width / cols, length / rows
    for i in range(16):
        angle = math.tau * i / 16
        u, v = math.cos(angle) / dx, math.sin(angle) / dy
        frequency = max(abs(u), abs(v))
        u, v = u / frequency, v / frequency
        radius = 1
        horizon = np.zeros_like(result)
        # Beyond eight height ranges even a full step obscures under 1.6%.
        while radius <= min(max(rows, cols), max(8 * depth * frequency, 1)):
            x, y = round(radius * u), round(radius * v)
            if repeat:
                sample = np.roll(height, (-y, -x), axis=(0, 1))
            else:
                sample = height[np.clip(np.arange(rows) + y, 0, rows-1)[:, None],
                                np.clip(np.arange(cols) + x, 0, cols-1)]
            slope = (sample - height) * (depth / math.hypot(x * dx, y * dy))
            np.maximum(horizon, slope, out=horizon)
            radius = round(radius * 1.5)
        result += 1 / (1 + horizon * horizon)
    return result / 16


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--size', nargs=2, type=float, required=True, metavar=('WIDTH', 'LENGTH'))
    parser.add_argument('--depth', required=True, type=float)
    parser.add_argument('--clamp', action='store_true')
    args = parser.parse_args()
    if not all(math.isfinite(n) and n > 0 for n in (*args.size, args.depth)):
        parser.error('tile dimensions and black-to-white depth must be positive and finite')
    if args.output.exists() or args.output.suffix.lower() != '.png':
        parser.error('choose a new output PNG')
    with Image.open(args.source) as image:
        if image.mode not in ('L', 'LA', 'RGB', 'RGBA', 'I;16'):
            parser.error('expected a grayscale or RGB height map')
        channel = np.asarray(image if len(image.getbands()) == 1 else image.getchannel(0))
        height = channel.astype(np.float32) / np.iinfo(channel.dtype).max
    ao = visibility(height, *args.size, args.depth, not args.clamp)
    with args.output.open('xb') as stream:
        Image.fromarray(np.rint(ao * 255).astype(np.uint8)).save(stream, format='PNG')


if __name__ == '__main__':
    main()
