"""Paired adaptive street check. Supply the Linux build, unpacked maps and output directory."""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image


def capture(build, maps, dest, api, h, case):
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", JUDAS_GRAPHICS=api, JUDAS_RELIEF_TEST="1",
               JUDAS_RELIEF_STREET=str(maps), JUDAS_RELIEF_STATS="1")
    for key in ("1080", "DENSE", "PRESSURE", "ORIGINAL_EAVES"):
        env.pop("JUDAS_STREET_" + key, None)
    if h == 1080:
        env["JUDAS_STREET_1080"] = "1"
    if case != "street":
        env["JUDAS_STREET_DENSE"] = "1"
    if case == "pressure":
        env["JUDAS_STREET_PRESSURE"] = "1"
    dest.mkdir(parents=True, exist_ok=True)
    log = dest / "run.log"
    with tempfile.TemporaryDirectory(dir=dest) as tmp:
        with log.open("w") as f:
            subprocess.run([build / "judas_material_tests", tmp], env=env, stdout=f,
                           stderr=subprocess.STDOUT, check=True, timeout=120)
        for path in Path(tmp).glob("*.ppm"):
            if case == "street" or path.stem in ("0", "90"):
                Image.open(path).save(dest / (path.stem + ".png"), compress_level=1)
    text = log.read_text()
    peak = max(map(int, re.findall(r"peak (\d+)", text)))
    assert peak <= 24 * 1024**2
    draws = re.findall(r"GPU patches (\d+) -> (\d+)", text)
    assert any(int(a) == (32 if case == "street" else 512) and int(b) > int(a) for a, b in draws)
    if case != "pressure":
        assert "flat fallback" not in text
    frames = re.findall(r"^frame (\d+) (\d+) ([\d.]+)", text, re.M)
    assert [int(f[0]) for f in frames[:183]] == [0] + list(range(91))*2
    counts = [int(f[1]) for f in frames]
    if case == "pressure":
        # This deliberately oversubscribes even the minimum tessellation
        # level. The same resident streams may serve both ends of the sweep.
        assert "flat fallback" in text and peak >= 23 * 1024**2
        assert max(counts) <= 2 * (peak // (3 * 56) + 96 * 512 + 6)
    else:
        assert counts[0] > counts[91] and counts[92] > counts[182]
    warm = np.asarray([float(f[2]) for f in frames[92:183]])
    print(dest.name, "peak bytes", peak, "first ms", frames[0][2], "warm p50/95/99/max",
          np.percentile(warm, [50, 95, 99, 100]), "fallback draws", text.count("flat fallback"))
    return counts


def check(build, maps, out):
    for case, h in (("street", 720), ("street", 1080), ("dense", 1080), ("pressure", 1080)):
        gl, vk = [out / f"{case}-{api}-{h}" for api in ("opengl", "vulkan")]
        a = capture(build, maps, gl, "opengl", h, case)
        b = capture(build, maps, vk, "vulkan", h, case)
        assert a == b, (case, h, "different submission counts")
        for path in gl.glob("*.png"):
            left, right = [np.asarray(Image.open(p), dtype=np.int16) for p in (path, vk / path.name)]
            assert left.shape == (h, h*16//9, 3)
            assert np.abs(left-right).mean() < 1, path
            if case == "street":
                # A continuous facade should not reveal a strip of clear sky below the roof.
                sky = np.all(left == left[0, -1], axis=2)
                # At the free end of the row the roof extends past the facade.
                # Count only clear pixels enclosed by the row on both sides.
                inside = np.maximum.accumulate(~sky, axis=1) & np.maximum.accumulate(~sky[:, ::-1], axis=1)[:, ::-1]
                holes = np.count_nonzero(sky & inside & np.maximum.accumulate(~sky, axis=0))
                assert holes < 32, (path, holes)
                assert left.mean() > 70, path


if __name__ == "__main__":
    check(*(Path(arg).resolve() for arg in sys.argv[1:]))
