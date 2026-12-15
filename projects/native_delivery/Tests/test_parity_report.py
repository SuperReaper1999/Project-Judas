"""Negative controls for the exported-player and generated language coverage report."""
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from compiled_matrix import REPO, digest
from language_campaign import emitter_hash, language, paired_writes, SUITES
from parity_report import CHECKS, coverage, generated_ok, observation, observe, read_trace
from parity_snapshot import check_complete, encode, pixel_difference, verify_images, witnesses
from prove_services import CASES, HERE
from prove_surface import check_names

INVENTORY = dict(nativeOperations=["unseen", "valid", "velocity"], callbacks=["start", "uiUpdate", "restore"])
GAME = ("callback start undefined", "operation valid true",
        "operation velocity throw", "operation velocity object")


def key_order():
    return dict(index=1, family="propertyKeyOrder", sourceHash="c"*64, input=dict(marker=42),
                native=json.dumps('[42,"TypeError",42,"TypeError",false]'),
                reference=json.dumps('[42,"TypeError","TypeError",false]'))


def forwarded_write():
    effects = '[9,5],[["get","length"],["define","length",["value"]],"size","size"]'
    return dict(index=2, family="proxyReceiver", sourceHash="e"*64, input=dict(first=9, length=2),
                native=json.dumps('[true,'+effects+']'), reference=json.dumps('["TypeError",'+effects+']'))


class ParityReport(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name)

    def trace(self, mode, events=GAME, route="api", binary=None):
        root = self.folder / mode
        root.mkdir(exist_ok=True)
        path = root / (route+".trace")
        path.with_suffix(".sha256").write_text((binary or ("a" if mode == "native" else "b")) * 64)
        path.write_text("graphics\n" + "".join((e if e.startswith("JudasJSWait") else
                                              f"JudasJSParity {mode} {e}") + "\n" for e in events))
        return path

    def test_identical_players_cannot_validate_shared_regressions(self):
        for mode in ("native", "source"):
            path = self.trace(mode)
            path.with_suffix(".log").write_text("0,id,45\nJS: accepted\n")
        _, events, _, _ = read_trace(path, INVENTORY)
        recorded = {"surface": {"api": observation("surface", path, events)}}
        observe(self.folder, INVENTORY, "surface", recorded)
        for field in ("events", "trajectory", "gameplay"):
            changed = dict(recorded["surface"]["api"], **{field: "a"*64})
            with self.assertRaisesRegex(RuntimeError, "changed recorded " + field):
                observe(self.folder, INVENTORY, "surface", {"surface": {"api": changed}})
        with self.assertRaisesRegex(RuntimeError, "stale route recordings"):
            observe(self.folder, INVENTORY, "surface", {"surface": dict(recorded["surface"], extra={})})

    def test_terrain_wait_preserves_the_measured_gameplay_step_count(self):
        from player_trace import rows
        sample = self.folder / "world.log"
        frame = ",".join(["0"] * 17)
        for waits in (0, 4):
            sample.write_text("[TestHarness] before terrain wait at frame 0 fixed steps 2\n"
                              f"[TestHarness] service terrain ready after {waits} wait frames at frame 0\n"
                              f"{frame},{0 if waits else 2},0\n")
            self.assertEqual(rows(sample), [frame + ",2,0"])
        sample.write_text(sample.read_text().replace(frame + ",0,0", frame + ",1,0"))
        with self.assertRaisesRegex(RuntimeError, "unexpected fixed steps"):
            rows(sample)

    def test_shared_omissions_and_duplicate_names(self):
        inventory = dict(symbols=[dict(symbol="input"), dict(symbol="time")])
        check_names(["time", "input"], inventory)
        for names in (["input"], ["input","unexpected"], ["time","input","input"]):
            with self.assertRaisesRegex(RuntimeError, "differ from inventory"):
                check_names(names, inventory)

    def test_order_and_recovery(self):
        wait = ("JudasJSWait begin", "operation unseen false", "callback uiUpdate undefined", "JudasJSWait end")
        self.trace("native", GAME + wait)
        self.trace("source", GAME + wait * 3)
        observations, routes, _ = observe(self.folder, INVENTORY, "surface")
        self.assertEqual(routes["api"]["orderedCalls"], 4)
        for mode in ("native", "source"):
            self.assertEqual(routes["api"]["traces"][mode], digest(self.folder / mode / "api.trace"))
        self.assertEqual(routes["api"]["sourceWaitFrames"], 3)
        self.assertFalse(routes["api"]["sameWaitSequence"])
        report = coverage(INVENTORY, {"surface":observations})
        self.assertEqual(report["nativeOperations"]["open"], ["unseen"])
        self.assertEqual(report["nativeOperations"]["trueOnly"], ["valid"])
        self.assertEqual(report["nativeOperations"]["paired"]["velocity"]["surface"], ["object", "throw"])
        self.assertEqual(report["callbacks"]["open"], ["restore", "uiUpdate"])

    def test_image_mismatch_preserved_and_changes_detected(self):
        images = []
        for mode in ("native", "source"):
            path = self.folder / mode / "scene.png"
            path.parent.mkdir()
            path.write_bytes(mode.encode())
            images.append(digest(path))
        item = dict(screenshots=images, imageMatch=False)
        verify_images(self.folder, item)
        with self.assertRaisesRegex(RuntimeError, "changed image comparison"):
            verify_images(self.folder, dict(item, imageMatch=True))
        path.write_bytes(b"different")
        with self.assertRaisesRegex(RuntimeError, "changed image comparison"):
            verify_images(self.folder, item)

    def test_throw_only_is_not_a_successful_return(self):
        for mode in ("native", "source"):
            self.trace(mode, GAME[:-1])
        events, _, _ = observe(self.folder, INVENTORY, "surface")
        result = coverage(INVENTORY, {"surface":events})["nativeOperations"]
        self.assertEqual(result["returned"], 1)
        self.assertEqual(result["exceptionsOnly"], {"velocity":{"surface":["throw"]}})

    def test_pixel_bound_includes_alpha_and_rgb(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("Pillow required only for snapshot image analysis")
        for mode in ("native", "source"):
            root = self.folder / mode
            root.mkdir()
            frame = Image.new("RGBA", (20, 15))
            if mode == "native":
                frame.putpixel((5, 8), (0, 0, 0, 15))
                frame.putpixel((9, 3), (1, 0, 0, 0))
            frame.save(root / "scene.png")
        self.assertEqual(pixel_difference(self.folder), dict(size=(20, 15), bounds=(5,3,10,9), pixels=2))

    def test_outcome_witnesses(self):
        a = {("operation","velocity"):{"false","throw"}, ("operation","valid"):{"null"}}
        b = {("operation","velocity"):{"false"}, ("operation","unseen"):{"throw"}}
        index = witnesses(coverage(INVENTORY, {"matrix:game":b, "game":a})["nativeOperations"])
        self.assertEqual(index["falseOnly"], ["velocity"])
        self.assertEqual(index["nullOnly"], ["valid"])
        self.assertEqual(index["alsoThrew"], ["velocity"])
        self.assertEqual(index["exceptionsOnly"], ["unseen"])
        self.assertEqual(index["witnesses"]["velocity"], dict(false="game",throw="game"))
        self.assertEqual(json.loads(encode(index)), index)

    def test_fixtures_are_registered(self):
        self.assertTrue(CASES.keys() <= CHECKS.keys())
        self.assertEqual({p.stem for p in (HERE/"services").glob("*.js")}, set(CASES))

    def test_snapshot_rejects_interrupted_dirty_and_partial_runs(self):
        record = dict(schema=2, source=dict(dirty=False), failures={}, unrun=[], cases={}, pending=[])
        for changes in ({}, dict(completed="yes",source=dict(dirty=True)), dict(completed="yes"),
                        dict(completed="yes",pending=["game"]), dict(completed="yes",failures={"game":"error"})):
            with self.assertRaises(RuntimeError):
                check_complete({**record, **changes}, INVENTORY)

    def test_incomplete_duplicated_and_different_routes(self):
        self.trace("native")
        with self.assertRaisesRegex(RuntimeError, "incomplete pair"):
            observe(self.folder, INVENTORY, "surface")
        for other in (GAME[::-1], GAME[:-1], GAME + GAME[:1], GAME[:-1] + ("operation velocity string",),
                      GAME[:1]+("operation valid false",)+GAME[2:]):
            self.trace("source", other)
            with self.assertRaisesRegex(RuntimeError, "gameplay call"):
                observe(self.folder, INVENTORY, "surface")
        self.trace("source", binary="a")
        with self.assertRaisesRegex(RuntimeError, "same player"):
            observe(self.folder, INVENTORY, "surface")
        self.trace("source")
        with self.assertRaisesRegex(RuntimeError, "expected routes"):
            observe(self.folder, INVENTORY, "chain")
        (self.folder / "source/api.trace").write_text("JudasJSParity native callback start undefined\n")
        with self.assertRaisesRegex(RuntimeError, "identity changed|duplicate"):
            observe(self.folder, INVENTORY, "surface")

    def test_unusable_traces(self):
        for extra in ((), ("operation bogus number",), ("operation valid bogus",),
                      ("JudasJSWait end",), ("JudasJSWait begin",),
                      ("JudasJSWait begin","callback restore undefined","JudasJSWait end")):
            path = self.trace("native", GAME + extra if extra else ())
            with self.assertRaises(RuntimeError):
                read_trace(path, INVENTORY)
        path = self.trace("native")
        with path.open("a") as out:
            out.write("JudasJSParity source callback start undefined\n")
        with self.assertRaisesRegex(RuntimeError, "inconsistent runtime"):
            read_trace(path, INVENTORY)

    def test_partial_stale_and_replayed_language_reports(self):
        src = dict(suite="core", referenceEngine="v8", v8="test", recorded=[], generator=digest(REPO / "tests/GeneratedPrograms.mjs"), emitter=emitter_hash(),
                   count=1, completed=1, unique=1, seed=13, start=2, check="a"*64, families={"example":1},
                   failures=[{"index":2}], exceptions={})
        path = self.folder / "core.json"
        path.write_text(json.dumps(src))
        report = language(self.folder)
        self.assertEqual(report["missingSuites"], sorted(set(SUITES) - {"core"}))
        self.assertEqual(report["smallerSuites"], ["core"])
        self.assertEqual(report["mismatches"], 1)
        self.assertEqual(report["missingControls"], ["core"])
        self.assertFalse(generated_ok(report))
        for changes in (dict(generator="old"), dict(emitter="old"), dict(completed=0),
                        dict(interrupted=True), dict(families={"replay":1}), dict(suite="other"),
                        dict(check="bad"), dict(referenceEngine=None), dict(recorded=[2,2]), dict(recorded=[1]), dict(families={"a":-1,"b":2})):
            path.write_text(json.dumps({**src, **changes}))
            with self.assertRaises(RuntimeError):
                language(self.folder)
        path.write_text(json.dumps(src))
        (self.folder / "arrays.json").write_text(json.dumps(dict(src, suite="arrays", check="b"*64)))
        with self.assertRaisesRegex(RuntimeError, "mixed language"):
            language(self.folder)
        (self.folder / "arrays.json").write_text(json.dumps(dict(src, suite="arrays",seed=12)))
        with self.assertRaisesRegex(RuntimeError, "mixed language campaign"):
            language(self.folder)

    def test_separate_outcomes_do_not_mask_bad_writes(self):
        write = forwarded_write()
        sample = dict(suite="descriptors",start=0,count=8,families=dict(proxyReceiver=1),
                      failures=[],separateContracts=[write],observations=[{}, {}, write])
        self.assertEqual(paired_writes(sample), [2])
        for wrong in ([], [write,write], [dict(write,reference='"throw:TypeError"')],
                      [dict(write,index=9)], [dict(write,native=write["reference"])],
                      [dict(write,reference=write["native"])], [dict(write,sourceHash="9"*64)],
                      [dict(write,input=dict(first=7,length=2))]):
            with self.assertRaises(RuntimeError):
                paired_writes(dict(sample,separateContracts=wrong))
        failed = dict(sample,separateContracts=[],failures=[dict(index=2,family="proxyReceiver")])
        self.assertEqual(paired_writes(failed), [])

    def test_property_key_order_retains_both_exact_results(self):
        pair = key_order()
        sample = dict(suite="receivers", start=1, count=7, families=dict(propertyKeyOrder=1),
                      failures=[], separateContracts=[pair], observations=[pair])
        self.assertEqual(paired_writes(sample), [1])
        for wrong in (dict(suite="descriptors"), dict(observations=[]), dict(separateContracts=[]),
                      dict(failures=[dict(index=1, family="other")]),
                      dict(observations=[dict(pair, sourceHash="d"*64)])):
            with self.assertRaises(RuntimeError):
                paired_writes({**sample, **wrong})
        for change in (dict(input=dict(marker=True)), dict(input=dict(marker=-1)),
                       dict(input=dict(marker=2**32)), dict(input=dict(marker=40)),
                       dict(family="proxyReceiver"), dict(native=pair["reference"]),
                       dict(reference=pair["native"])):
            bad = {**pair, **change}
            with self.assertRaises(RuntimeError):
                paired_writes(dict(sample, separateContracts=[bad], observations=[bad]))

    def test_controls_and_distinct_programs_are_required(self):
        for suite,count in SUITES.items():
            record = dict(suite=suite, referenceEngine="v8", v8="test", recorded=[], recordingControl=True,
                          generator=digest(REPO / "tests/GeneratedPrograms.mjs"),
                          emitter=emitter_hash(), count=count, completed=count, unique=count,
                          check="a"*64, seed=44, start=0, exceptions={}, failures=[], families={"probe":count},
                          negativeControl=dict(bytesBefore=30,bytesAfter=19),compileControl=-2,unsettledControl=-3)
            if suite == "descriptors":
                record.update(families={"probe":count-1,"proxyReceiver":1},separateContracts=[forwarded_write()])
            if suite == "receivers":
                record.update(families={"probe":count-1,"propertyKeyOrder":1},separateContracts=[key_order()])
            for row in record.get("separateContracts", ()):
                row["reference"] = row["native"]
            (self.folder / (suite+".json")).write_text(json.dumps(record))
        report = language(self.folder)
        self.assertTrue(generated_ok(report))
        self.assertEqual(report["separateContracts"], 2)
        self.assertEqual(report["matched"],sum(SUITES.values())-2)
        receivers = self.folder / "receivers.json"
        original = receivers.read_text()
        removed = json.loads(original)
        removed.update(families={"probe":removed["count"]}, separateContracts=[])
        receivers.write_text(json.dumps(removed))
        self.assertFalse(generated_ok(language(self.folder)))
        receivers.write_text(original)
        path = self.folder / "async.json"
        base = json.loads(path.read_text())
        for changes in (dict(recordingControl=False), dict(compileControl=None), dict(negativeControl={}), dict(unsettledControl=None),
                        dict(unique=1),dict(failures=[dict(index=2)])):
            path.write_text(json.dumps({**base,**changes}))
            self.assertFalse(generated_ok(language(self.folder)))


if __name__ == "__main__":
    unittest.main()
