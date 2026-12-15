"""Small controls for the private Carnage replay. No game assets or GPU needed."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest

from prove_carnage import (CUT, INSPECT, RELEASE, SCENE, SLOT, checkpoint, continuation_messages,
                           observe, releases, routes, service, timeline)


def number(value):
    return struct.pack("<I", value)


def string(value):
    data = value.encode() if isinstance(value, str) else value
    return number(len(data)) + data


def envelope(ids, version=2, name=SLOT):
    scene = "JudasScene 3\n" + "".join(
        f'object {i} "Sample"\n  body dynamic box\nend\n' for i in ids)
    scene += 'object 100 "Floor"\n  body static box\nend\n'
    payload = number(1) + string("entities") + number(2) + string(string(scene))
    header = (number(version) + string("project") + string(SCENE) + string("content") +
              string(name) + string("{}") + struct.pack("<Q", 10) + number(1) +
              string(hashlib.sha256(payload).hexdigest()) + string("build"))
    if version == 3:
        header += string("mods")
    return string("JudasGameSave") + string(header) + string(payload)


class CarnageCheckpoint(unittest.TestCase):
    def test_split_preserves_held_axis_and_delays_scene_check(self):
        with TemporaryDirectory() as tmp:
            write, resume, coast = [p.read_text().splitlines() for p in routes(Path(tmp))]
        self.assertIn("AXIS vehicle_throttle 1 100 166", write)
        self.assertIn("AXIS vehicle_throttle 1 1 255", resume)
        self.assertIn("ACTION shot 1 45 53", resume)
        self.assertFalse(any(s.startswith(("AXIS ", "ACTION ")) for s in coast))
        for route in (resume, coast):
            self.assertIn("WAIT_SERVICES save 30000 0", route)
            self.assertIn(f"EXPECT_SCENE {SCENE} 1", route)
        self.assertIn("SCREENSHOT 45 @OUTPUT@/210.png", resume)

    def test_slot_header_checksum_body_ids_and_order(self):
        ids = ["1", "2", "7", "3", "4", "5", "6"]
        with TemporaryDirectory() as tmp:
            slot = Path(tmp) / "probe.save"
            for version in (2, 3):
                slot.write_bytes(envelope(ids, version))
                saved = checkpoint(slot, sorted(ids))
                self.assertEqual(saved["scene"], SCENE)
                self.assertEqual(saved["ids"], ids)
                self.assertEqual(saved["order"], [0, 1, 3, 4, 5, 6, 2])
                info = json.loads(subprocess.check_output([sys.executable, INSPECT, slot]))
                self.assertEqual(info["entities"]["bodies"], {"dynamic": 7, "static": 1})
            slot.write_bytes(envelope(ids[:-1] + ["3"]))
            with self.assertRaisesRegex(RuntimeError, "unexpected saved bodies"):
                checkpoint(slot, sorted(ids))
            slot.write_bytes(envelope(ids, name="different"))
            with self.assertRaisesRegex(RuntimeError, "bad slot"):
                checkpoint(slot, sorted(ids))
            slot.write_bytes(envelope(ids)[:-1] + b"!")
            bad = subprocess.run([sys.executable, INSPECT, slot], capture_output=True)
            self.assertNotEqual(bad.returncode, 0)
            self.assertIn(b"checksum mismatch", bad.stderr)

    def test_fixed_id_mapping_keeps_motion_and_new_bodies_observable(self):
        def row(bodies, steps):
            return ",".join(["0"] * 17 + [steps, "0"] + [str(i) for i in bodies for _ in range(6)])

        ref = row(range(8), "1")
        after = row([0, 1, 6, 2, 3, 4, 5, 7], "0")
        order = [0, 1, 3, 4, 5, 6, 2]
        self.assertEqual(observe(ref, range(7), True), observe(after, order, True))
        self.assertNotEqual(observe(ref, range(7)), observe(after, order))
        for moved in ([0, 1, 6, 2, 3, 4, 5, 8], [0, 1, 6, 3, 2, 4, 5, 7]):
            self.assertNotEqual(observe(ref, range(7)), observe(row(moved, "1"), order))

    def test_release_events_belong_to_the_upcoming_sample(self):
        with TemporaryDirectory() as tmp:
            log = Path(tmp) / "run.log"
            log.write_text("JS: FLEET Tank\n" + "".join(f"{f},0\n" for f in range(RELEASE - CUT)) +
                           "JS: RELEASE 7 Column\nJS: RELEASE 8 Roof\n45,0\nJS: RELEASE 9 Roof\n")
            self.assertEqual(releases(timeline(log, CUT)), [(210, "JS: RELEASE 7 Column"),
                             (210, "JS: RELEASE 8 Roof"), (211, "JS: RELEASE 9 Roof")])

    def test_only_initial_process_startup_can_repeat(self):
        direct = [(0, "JS: boot"), (23, "JS: enter"), (CUT, "JS: checkpoint"), (RELEASE, "JS: event")]
        resumed = [(CUT, "JS: boot"), (RELEASE, "JS: event")]
        self.assertTrue(continuation_messages(direct, resumed))
        for wrong in (resumed[1:], [resumed[0], *resumed], [resumed[0], direct[2], resumed[1]],
                      [resumed[0], (RELEASE + 1, "JS: event")]):
            self.assertFalse(continuation_messages(direct, wrong))

    def test_wait_must_match_one_service_boundary_and_step_count(self):
        with TemporaryDirectory() as tmp:
            log = Path(tmp) / "run.log"
            ready = "[TestHarness] service save ready after 10 wait frames at frame 0\n"
            paused = [",".join(["0"] * 19)]
            log.write_text(ready)
            self.assertEqual(service(log, 0, paused), 10)
            with self.assertRaisesRegex(RuntimeError, "boundary steps"):
                service(log, 0, [",".join(["0"] * 17 + ["1", "0"])])
            for wrong in ("", ready * 2, ready.replace("frame 0", "frame 1")):
                log.write_text(wrong)
                with self.assertRaisesRegex(RuntimeError, "service boundary"):
                    service(log, 0, paused)


if __name__ == "__main__":
    unittest.main()
