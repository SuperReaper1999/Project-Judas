"""Service waits must not hide extra or missing gameplay callbacks."""
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from prove_browser import probes


class BrowserProbes(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.path = Path(temp.name) / "load.log"

    def check(self, frames, waiting, restored=None, reset=None):
        def sample(sequence, restored=False, busy=False, time=1 / 60, position=6):
            return "JS: PLAYER_PROBE " + json.dumps(dict(sequence=sequence, restored=restored, busy=busy,
                                                          state={"time": time}, position=position))

        lines = [sample(**event) for event in waiting]
        lines.append(f"[TestHarness] service save ready after {frames} wait frames at frame 0")
        for i in (range(5, 55, 5) if restored is None else restored):
            lines.append(sample(i, restored=True, time=2 + i / 60, position=1))
        for i in (range(5, 40, 5) if reset is None else reset):
            lines.append(sample(i, time=(i - 1) / 60))
        self.path.write_text("\n".join(lines))
        return probes(self.path)

    def test_wait_boundaries(self):
        expected = self.check(0, [])
        self.assertEqual(len(expected), 17)
        for frames in (1, 3, 4, 8, 9, 10, 14):
            waiting = [dict(sequence=i, busy=True) for i in range(5, frames + 2, 5)]
            self.assertEqual(expected, self.check(frames, waiting))

    def test_invalid_wait(self):
        first = dict(sequence=5, busy=True)
        for waiting in ([], [first, first], [{**first, "time": 1}], [{**first, "busy": False}],
                        [{**first, "restored": True}], [{**first, "position": 4}]):
            with self.subTest(waiting=waiting), self.assertRaises(RuntimeError):
                self.check(4, waiting)

    def test_invalid_gameplay(self):
        with self.assertRaises(RuntimeError):
            self.check(3, [], restored=[5, *range(5, 55, 5)])
        with self.assertRaises(RuntimeError):
            self.check(3, [], reset=range(10, 40, 5))


if __name__ == "__main__":
    unittest.main()
