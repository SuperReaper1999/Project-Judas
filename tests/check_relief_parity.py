"""Check paired GL and Vulkan material captures, including two depth projections."""
import gzip
from pathlib import Path
import sys

import numpy as np
from PIL import Image


def read(path):
    with (path.open("rb") if path.exists() else gzip.open(str(path)+".gz", "rb")) as data:
        if path.suffix == ".ppm":
            return np.asarray(Image.open(data), dtype=float)
        return np.frombuffer(data.read(), dtype=np.float32)


def compare(root, scene, angle, h):
    runs = [root / f"{scene}-{angle}-{api}" for api in ("opengl", "vulkan")]
    receivers = [[read(run / f"{h}-{mode}-cast.ppm") for mode in range(3)] for run in runs]
    for off, pom, displaced in receivers:
        assert np.array_equal(off, pom)
        assert np.abs(off-displaced).mean() > .01
    for a, b in zip(*receivers):
        assert np.abs(a-b).mean() < 1
    del receivers
    for suffix in ("ppm", "depth", "cast"):
        images = [[read(run / f"{h}-{mode}.{suffix}") for mode in range(3)] for run in runs]
        for off, pom, displaced in images:
            if suffix == "ppm":
                assert np.any(off != pom), (scene, angle, h, "no parallax")
                assert np.any(off != displaced)
            else:
                assert np.array_equal(off, pom)
                assert (off < 1).any() and (displaced < 1).any()
                assert np.count_nonzero(abs(off-displaced) > 1e-5) > 100
        for mode, (a, b) in enumerate(zip(*images)):
            if suffix == "ppm":
                mask = np.any(a != a[0, 0], axis=2)
                delta = np.abs(a-b)[mask].mean()
                print(scene, angle, h, mode, suffix, "foreground MAE", delta)
                assert delta < 2
            else:
                mask = (a < 1) | (b < 1)
                mismatch = np.mean(np.abs(a-b)[mask] > 1e-5)
                print(scene, angle, h, mode, suffix, "depth mismatch", mismatch)
                assert mismatch < .01


if __name__ == "__main__":
    for material in ("synthetic", "brick"):
        for view in ("grazing", "edge"):
            for height in (720, 1080):
                compare(Path(sys.argv[1]), material, view, height)
