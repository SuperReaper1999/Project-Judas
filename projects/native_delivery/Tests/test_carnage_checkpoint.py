"""Small controls for the private Carnage replay. No game assets or GPU needed."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest

from compiled_replay import launch
from prove_carnage import (CHECKPOINTS, INSPECT, RELEASE, SCENE, SLOT, checkpoint, continuation_messages,
                           evaluate, observe, particles, releases, routes, service, timeline)

CUT = 165


def number(value):
    return struct.pack("<I", value)


def string(value):
    data = value.encode() if isinstance(value, str) else value
    return number(len(data)) + data


def envelope(ids, version=2, name=SLOT, state=None):
    scene = "JudasScene 3\n" + "".join(
        f'object {i} "Sample"\n  body dynamic box\nend\n' for i in ids)
    scene += 'object 100 "Floor"\n  body static box\nend\n'
    payload = number(1 + (state is not None)) + string("entities") + number(2) + string(string(scene))
    if state is not None:
        scripts = number(1) + struct.pack("<QQ", 1000, 1) + string(json.dumps(state))
        payload += string("scripts") + number(1) + string(scripts)
    header = (number(version) + string("project") + string(SCENE) + string("content") +
              string(name) + string("{}") + struct.pack("<Q", 10) + number(1) +
              string(hashlib.sha256(payload).hexdigest()) + string("build"))
    if version == 3:
        header += string("mods")
    return string("JudasGameSave") + string(header) + string(payload)


class CarnageCheckpoint(unittest.TestCase):
    def test_source_replay_keeps_script_identity_separate_from_player_info(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            package, output = root / "Impact", root / "proof"
            package.mkdir()
            output.mkdir()
            player = package / "judas"
            player.write_text("""#!/bin/sh
if [ "$1" = "--build-info-json" ]; then
  echo '{"build_id":"source-test"}'
else
  echo 'JSON-contexts=0'
  echo '0,position'
fi
""")
            player.chmod(0o700)
            script = package / "route.js"
            script.write_text("export default class Route {}")
            route = root / "input.txt"
            route.write_text("FRAMES 1\n")
            args = SimpleNamespace(build=package, launcher=None, route=route, project=script,
                                   graphics="opengl", size="640x360", profile_depth=None, timing_from=None)
            run = launch("source", package, output, args)
            expected = hashlib.sha256(script.read_bytes()).hexdigest()
            self.assertEqual(run["scripts"], {"route.js": expected})
            self.assertEqual(json.loads((output / "identity.json").read_text())["package"]["route.js"], expected)
            self.assertEqual(json.loads((output / "SOURCE_BUILD_INFO.json").read_text()), {"build_id": "source-test"})
            args.build = root
            (root / "judas").write_text("different player")
            with self.assertRaisesRegex(RuntimeError, "source player changed"):
                launch("source", package, output, args)

    def test_split_preserves_held_axis_and_delays_scene_check(self):
        with TemporaryDirectory() as tmp:
            direct, write, resume, coast = [p.read_text().splitlines() for p in routes(Path(tmp), CUT)]
        self.assertEqual(sum(s.startswith("SCREENSHOT ") for s in direct), 7)
        self.assertIn("AXIS vehicle_throttle 1 100 166", write)
        self.assertIn("AXIS vehicle_throttle 1 1 255", resume)
        self.assertIn("ACTION shot 1 45 53", resume)
        self.assertFalse(any(s.startswith(("AXIS ", "ACTION ")) for s in coast))
        for route in (resume, coast):
            self.assertIn("WAIT_SERVICES save 30000 0", route)
            self.assertIn(f"EXPECT_SCENE {SCENE} 1", route)
        self.assertIn("SCREENSHOT 45 @OUTPUT@/210.png", resume)

    def test_later_checkpoint_changes_offset_and_retains_original_views(self):
        with TemporaryDirectory() as tmp:
            direct, write, resume, coast = [p.read_text().splitlines() for p in routes(Path(tmp), 190)]
            with self.assertRaisesRegex(RuntimeError, "unqualified checkpoint"):
                routes(Path(tmp), RELEASE)
        self.assertIn("SCREENSHOT 165 @OUTPUT@/165.png", direct)
        self.assertIn("SCREENSHOT 190 @OUTPUT@/190.png", direct)
        self.assertIn("SCREENSHOT 190 @OUTPUT@/190.png", write)
        self.assertIn("AXIS vehicle_throttle 1 100 191", write)
        self.assertIn("FRAMES 260", resume)
        self.assertIn("AXIS vehicle_throttle 1 1 230", resume)
        self.assertIn("SCREENSHOT 20 @OUTPUT@/210.png", resume)
        self.assertIn("EXPECT_VIEWPORT 1920 1080 258", resume)
        self.assertIn("FRAMES 46", coast)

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

    def test_post_collapse_applies_action_only_before_the_save(self):
        with TemporaryDirectory() as tmp:
            direct, write, resume, coast = [p.read_text().splitlines() for p in routes(Path(tmp), 235)]
        self.assertEqual(direct.count("SCREENSHOT 235 @OUTPUT@/235.png"), 1)
        self.assertIn("ACTION shot 1 210 218", write)
        self.assertIn("AXIS vehicle_throttle 1 100 236", write)
        self.assertIn("AXIS vehicle_throttle 1 1 185", resume)
        self.assertFalse(any(s.startswith("ACTION ") for s in resume + coast))
        self.assertIn("FRAMES 215", resume)
        self.assertEqual([s for s in resume if s.startswith("SCREENSHOT ")], [
            "SCREENSHOT 24 @OUTPUT@/259.png", "SCREENSHOT 115 @OUTPUT@/350.png",
            "SCREENSHOT 205 @OUTPUT@/440.png"])
        self.assertIn("FRAMES 46", coast)

    def test_post_collapse_requires_distinct_debris_and_the_saved_release_order(self):
        authored = [str(i) for i in range(1, 8)]
        debris = ["7601", "7602", "7603", "7606"]
        released = ["8256", "8255"]
        ids = authored + debris[::-1] + released[::-1]
        state = {"rubbleTime": 2, "loose": [{"id": int(i), "removed": False} for i in released]}
        with TemporaryDirectory() as tmp:
            slot = Path(tmp) / "probe.save"
            slot.write_bytes(envelope(ids, state=state))
            info = checkpoint(slot, authored, released)
            self.assertEqual([ids[i] for i in info["order"]], authored + debris + released)
            with self.assertRaisesRegex(RuntimeError, "live collapse"):
                checkpoint(slot, authored, released[::-1])
            slot.write_bytes(envelope(ids[0:7] + ids[8:], state=state))
            with self.assertRaisesRegex(RuntimeError, "unexpected saved bodies"):
                checkpoint(slot, authored, released)

    def test_after_burst_checkpoint_preserves_all_views_and_particle_diagnostic(self):
        with TemporaryDirectory() as tmp:
            direct, write, resume, coast = [p.read_text().splitlines() for p in routes(Path(tmp), 337)]
            trace = Path(tmp) / "run.trace"
            trace.write_text("[HarnessPresent] frame=1 particles=377 capture=0\n"
                             "[HarnessPresent] frame=24 particles=375 capture=1\n")
            self.assertEqual(particles(trace, 235), {"259.png": 375})
        self.assertEqual([int(s.split()[1]) for s in direct if s.startswith("SCREENSHOT ")],
                         [165, 209, 210, 235, 259, 337, 350, 440])
        self.assertIn("ACTION shot 1 210 218", write)
        self.assertIn("AXIS vehicle_throttle 1 1 83", resume)
        self.assertFalse(any(s.startswith("ACTION ") for s in resume + coast))
        self.assertIn("FRAMES 113", resume)
        self.assertIn("SCREENSHOT 13 @OUTPUT@/350.png", resume)
        self.assertIn("SCREENSHOT 103 @OUTPUT@/440.png", resume)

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
        self.assertTrue(continuation_messages(direct, resumed, CUT))
        for wrong in (resumed[1:], [resumed[0], *resumed], [resumed[0], direct[2], resumed[1]],
                      [resumed[0], (RELEASE + 1, "JS: event")]):
            self.assertFalse(continuation_messages(direct, wrong, CUT))

    def test_matching_release_does_not_mask_late_drift_or_changed_images(self):
        def row(z):
            return ",".join(["0"] * 17 + ["1", "0", "0", "0", str(z)] + ["0"] * 39)

        events = [(RELEASE, "JS: RELEASE 7 Column")]
        for cut in CHECKPOINTS:
            views = {f"{f}.png": "image" for f in (209, 210, 235, 259, 350, 440) if f > cut}
            reference = {"samples": [row(-i) for i in range(450)], "screenshots": views}
            samples = reference["samples"][cut:]

            def check(images, resumed=events if cut < RELEASE else []):
                return evaluate(samples, images, resumed, reference, range(7), events, cut)

            self.assertTrue(check(views)["exact"])
            changed_view = check({**views, "350.png": "changed"})
            self.assertTrue(changed_view["exactSimulation"])
            self.assertFalse(changed_view["exact"])
            with self.assertRaisesRegex(RuntimeError, "visual comparison"):
                check({k: v for k, v in views.items() if k != "350.png"})
            if cut > RELEASE:
                self.assertFalse(check(views, [(cut + 1, events[0][1])])["releaseMatches"])
            samples[-1] = row(-448)
            result = check(views)
            self.assertTrue(result["releaseMatches"] and result["moving"] and result["bodyCountsMatch"])
            self.assertFalse(result["exact"])
            self.assertEqual(result["firstChange"], len(samples) - 1)
            self.assertEqual(result["tankErrorMetres"]["final"], 1)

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
