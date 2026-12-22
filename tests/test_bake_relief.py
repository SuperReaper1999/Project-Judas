"""Regression checks for the offline relief visibility bake."""
import sys
import unittest
import subprocess
import tempfile
from PIL import Image
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from bake_relief import normalized_height, visibility


class ReliefBake(unittest.TestCase):
    def test_grayscale_precision_and_no_overwrite(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            height = np.zeros((12, 12), dtype=np.uint16)
            height[:, 3:5] = 65535
            Image.fromarray(height).save(path / 'height.png')
            output = path / 'ao.png'
            command = [sys.executable, str(Path(__file__).resolve().parents[1] /
                       'tools/bake_relief.py'), str(path / 'height.png'), str(output),
                       '--size', '1', '1', '--depth', '0.2']
            subprocess.run(command, check=True)
            with Image.open(output) as baked:
                self.assertEqual(baked.mode, 'L')
                self.assertLess(baked.getpixel((2, 3)), baked.getpixel((3, 3)))
            original = output.read_bytes()
            self.assertNotEqual(subprocess.run(command, capture_output=True).returncode, 0)
            self.assertEqual(output.read_bytes(), original)

    def test_png_decoder_precision(self):
        samples = np.array([[0, 1, 32768, 65535]], dtype=np.uint16)
        for dtype in (np.uint16, np.int32):
            with self.subTest(dtype=dtype):
                decoded = Image.fromarray(samples.astype(dtype))
                decoded.format = 'PNG'
                np.testing.assert_array_equal(normalized_height(decoded),
                                              samples.astype(np.float32) / 65535)

    def test_reject_unsupported_integer_maps(self):
        for source, value in [('TIFF', 1), ('PNG', -1), ('PNG', 65536)]:
            with self.subTest(source=source, value=value):
                decoded = Image.new('I', (1, 1), value)
                decoded.format = source
                with self.assertRaises(ValueError):
                    normalized_height(decoded)

    def test_constant_height(self):
        h = np.full((16, 32), .4, dtype=np.float32)
        np.testing.assert_array_equal(visibility(h, 1, 2, .1), np.ones_like(h))

    def test_tile_boundary_and_depth(self):
        h = np.zeros((16, 32), dtype=np.float32)
        h[:, 0] = 1
        ao = visibility(h, 2, 1, .15)
        self.assertEqual(ao[0, 0], 1)
        self.assertLess(ao[0, -1], visibility(h, 2, 1, .15, False)[0, -1])
        self.assertLess(ao[0, 1], visibility(h, 2, 1, .05)[0, 1])
        np.testing.assert_allclose(ao, visibility(h.T, 1, 2, .15).T, atol=1e-6)
        np.testing.assert_allclose(ao, visibility(h, 20, 10, 1.5), atol=1e-6)


if __name__ == '__main__':
    unittest.main()
