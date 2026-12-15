"""Negative controls for the QuickJS-free CTest campaign."""
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import qualify_native_suite as suite


class NativeSuite(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.xml = self.root / "batch.xml"
        self.receipt = self.root / "RESULTS.json"
        self.source = {"source_fingerprint": "fresh", "build_id": "candidate"}
        self.case = "prealpha.script"
        self.target = "judas_script_tests"
        self.cases = {self.case: self.target}
        self.proof = {"passed": True, "expectedSourceIdentity": self.source, "tests": [
            {"name": "script", "buildIdentity": self.source, "binarySha256": "linked", "binarySha256After": "linked"}]}
        self.receipt.write_text(json.dumps(self.proof))
        self.result = (f'<testcase name="{self.case}" status="run"><system-out>{self.receipt}\n'
                       '</system-out></testcase>')

    def checked(self, xml):
        self.xml.write_text("<testsuite>" + xml + "</testsuite>")
        with patch.object(suite, "REPO", self.root):
            return suite.record(self.xml, [self.case], self.cases, {self.target: "linked"}, self.source)[self.case]

    def test_cases_sharing_a_binary_are_kept_together(self):
        cases = {"first": "one", "other": "two", "cold": "one", "tool": None}
        self.assertEqual(list(suite.groups(cases, 1)), [(["one"], ["first", "cold"]),
                                                      (["two"], ["other"]), ([], ["tool"])])

    def test_skips_and_missing_cases_cannot_pass(self):
        self.assertTrue(self.checked(self.result)["passed"])
        for marker in ("<skipped/>", "<failure/>", "<error/>"):
            self.assertFalse(self.checked(self.result.replace("</testcase>", marker + "</testcase>"))["passed"])
        for cases in ("", self.result * 2, self.result.replace("prealpha.script", "prealpha.other")):
            with self.assertRaises(RuntimeError):
                self.checked(cases)

    def test_stale_or_replaced_binary_cannot_pass(self):
        for field in ("binarySha256", "binarySha256After", "name"):
            self.proof["tests"][0][field] = "wrong"
            self.receipt.write_text(json.dumps(self.proof))
            with self.assertRaisesRegex(RuntimeError, "Mismatched receipt"):
                self.checked(self.result)
            self.proof["tests"][0][field] = "linked" if field != "name" else "script"
        self.proof["expectedSourceIdentity"] = {"source_fingerprint": "stale"}
        self.receipt.write_text(json.dumps(self.proof))
        with self.assertRaisesRegex(RuntimeError, "Mismatched receipt"):
            self.checked(self.result)

    def test_rejects_vm_link_or_symbols(self):
        for line in ("libjudas_quickjs.a", "libjudas_engine.a", "T JS_NewRuntime", "U JS_Eval"):
            with self.assertRaisesRegex(RuntimeError, "Unexpected dependency"):
                suite.check("contaminated", line)

    def test_only_transient_outputs_can_be_retired(self):
        binary = self.root / self.target
        (self.root / "judas-build-info-Release.json").write_text(json.dumps(self.source))
        cases = {self.case: self.target, "prealpha.tool": None}
        groups = [{self.case: {"passed": True}}, {"prealpha.tool": {"passed": True}}]

        replaced = False

        def execute(cmd, **kwargs):
            if cmd[0] == "cmake":
                binary.write_bytes(b"linked")
            elif replaced:
                binary.write_bytes(b"changed during test")
            return suite.subprocess.CompletedProcess(cmd, 0)

        with (patch.object(suite, "plan", return_value=(cases, {self.target: "link"})),
              patch.object(suite, "audit_binary"),
              patch.object(suite.subprocess, "run", execute)):
            for i, (existed, temporary) in enumerate(((False, True), (False, False), (True, True))):
                self.assertEqual(binary.exists(), existed)
                with patch.object(suite, "record", side_effect=groups):
                    self.assertTrue(suite.run(self.root, self.root / str(i), 1, 1, temporary))
                self.assertEqual(binary.exists(), existed or not temporary)
            binary.unlink()
            replaced = True
            with patch.object(suite, "record", side_effect=groups), self.assertRaisesRegex(RuntimeError, "changed"):
                suite.run(self.root, self.root / "replacement", 1, 1, True)
            self.assertEqual(binary.read_bytes(), b"changed during test")
            binary.unlink()
            binary.symlink_to(self.receipt)
            with self.assertRaisesRegex(RuntimeError, "symlink"):
                suite.run(self.root, self.root / "alias", 1, 1, True)
            self.assertTrue(binary.is_symlink())


if __name__ == "__main__":
    unittest.main()
