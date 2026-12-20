"""Compare the material fixture's grazing colour captures and raw shadow depth masks."""
from pathlib import Path
import sys

import numpy as np
from PIL import Image


def check(root, height):
    colours, outlines, shadows = [], [], []
    for mode in range(3):
        base = root / f"{height}-{mode}"
        rgb = np.asarray(Image.open(base.with_suffix(".ppm")))
        assert rgb.shape == (height, height * 16 // 9, 3)
        visible = np.any(rgb != rgb[0, 0], axis=2)
        # glReadPixels depth is bottom up. Both passes use the same clip matrix.
        depth = Image.open(base.with_suffix(".pgm"))
        shadow = np.asarray(depth.resize((rgb.shape[1], height), Image.Resampling.NEAREST))[::-1] > 0
        assert visible.mean() > .1
        disagreement = (visible ^ shadow).sum() / visible.sum()
        print(base, "colour vs shadow mask", f"{disagreement:.3%}")
        assert disagreement < .01
        colours.append(rgb)
        outlines.append(visible)
        shadows.append(shadow)
    assert np.array_equal(outlines[0], outlines[1])
    assert np.array_equal(shadows[0], shadows[1])
    shifted = np.abs(colours[0].astype(float) - colours[1]).max(axis=2) > 15
    print(height, "parallax changed", shifted.sum(), "pixels")
    assert shifted.sum() > outlines[0].sum() * .05
    assert (outlines[0] ^ outlines[2]).sum() > outlines[0].sum() * .1


if __name__ == "__main__":
    for resolution in (720, 1080):
        check(Path(sys.argv[1]), resolution)
