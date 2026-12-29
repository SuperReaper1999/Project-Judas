"""Offline module mapping and fail-closed export tests. No signing or SDK needed."""
import contextlib
import io
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import build_android_bundle as bundle
from build_android import parse_args


class AndroidBundleTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.proto = self.root / "proto.apk"
        self.output = self.root / "game.aab"
        self.module = self.root / "base.zip"
        self.files = {"AndroidManifest.xml": b"manifest", "resources.pb": b"resources",
                      "res/drawable/icon.png": b"icon", "META-INF/CERT.RSA": b"signature",
                      "classes.dex": b"dex", "assets/content/game.judasproj": b"game",
                      "lib/arm64-v8a/libmain.so": b"library"}
        with zipfile.ZipFile(self.proto, "w") as archive:
            for key, value in self.files.items():
                archive.writestr(key, value)
            self.payload = bundle.payload_hashes(archive)

    def test_project_export_is_explicit_and_never_accepts_signing_for_aab(self):
        project = self.root / "game" / "game.judasproj"
        apk, _ = parse_args([str(project), "--output", str(self.root / "game.apk")])
        self.assertEqual((apk.format, apk.abis, apk.preset),
                         ("apk", "arm64-v8a,x86_64", "development"))
        self.assertEqual(apk.key_alias, "judas-development")
        self.assertEqual(apk.password_env, "JUDAS_SIGNING_PASSWORD")
        common = [str(project), "--output", str(self.output)]
        jar = self.root / "local bundletool.jar"
        jar.touch()
        args = common + ["--format", "aab", "--bundletool", str(jar)]
        aab, _ = parse_args(args)
        self.assertEqual((aab.format, aab.abis, aab.bundletool), ("aab", "arm64-v8a", jar))
        self.assertIsNone(aab.keystore)
        self.assertIsNone(aab.password_env)
        self.assertIsNone(aab.key_alias)

        def rejected(words):
            with self.subTest(words=words), contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                parse_args(words)

        rejected(common)
        rejected(common + ["--format", "aab"])
        rejected(common + ["--bundletool", str(jar)])
        for extra in (["--keystore", "missing"], ["--key-alias", "test"], ["--password-env", "TEST"],
                      ["--preset", "release"], ["--abis", "arm64-v8a,x86_64"],
                      ["--output", str(project.parent / "inside.aab")],
                      ["--output", str(self.root / "wrong.apk")]):
            rejected(args + extra)
        self.output.write_bytes(b"keep")
        rejected(args)
        self.assertEqual(self.output.read_bytes(), b"keep")

    def test_mapping_drops_signature_and_rejects_unhandled_code(self):
        bundle.make_module(self.proto, self.module)
        with zipfile.ZipFile(self.module) as archive:
            self.assertEqual(set(archive.namelist()), {
                "manifest/AndroidManifest.xml", "dex/classes.dex", "resources.pb",
                "res/drawable/icon.png", "assets/content/game.judasproj", "lib/arm64-v8a/libmain.so"})
            self.assertEqual(archive.read("dex/classes.dex"), b"dex")
        with zipfile.ZipFile(self.proto, "a") as archive:
            archive.writestr("classes2.dex", b"extra")
        with self.assertRaisesRegex(ValueError, "Unexpected"):
            bundle.make_module(self.proto, self.module)

    def test_payload_and_manifest_checks(self):
        bundle.make_module(self.proto, self.module)
        with zipfile.ZipFile(self.module) as module, zipfile.ZipFile(self.root / "inventory.zip", "w") as z:
            z.writestr("BundleConfig.pb", b"config")
            for name in module.namelist():
                z.writestr("base/" + name, module.read(name))
        xml = '<manifest package="game" xmlns:a="http://schemas.android.com/apk/res/android">{}</manifest>'
        camera = '<uses-permission a:name="android.permission.CAMERA"/>'

        def check(entries="", permissions=(), payload=None):
            bundle.verify_bundle(self.root / "inventory.zip", self.payload if payload is None else payload,
                                 xml.format(entries), permissions, "game")

        check()
        check(camera, ["android.permission.CAMERA"])
        for entry in (camera, camera.replace("permission ", "permission-sdk-23 ")):
            with self.assertRaisesRegex(ValueError, "permissions"):
                check(entry)
        for name in self.payload:
            with self.assertRaisesRegex(ValueError, "changed"):
                check(payload={**self.payload, name: "0" * 64})
        with zipfile.ZipFile(self.root / "inventory.zip", "a") as archive:
            archive.writestr("feature/resources.pb", b"extra")
        with self.assertRaisesRegex(ValueError, "one base"):
            check()

    def test_no_clobber_and_failure_cleanup(self):
        self.output.write_bytes(b"keep")
        with self.assertRaises(FileExistsError):
            bundle.export(self.proto, self.output, self.root, self.proto)
        self.assertEqual(self.output.read_bytes(), b"keep")
        other = self.root / "other.aab"
        with self.assertRaises(FileNotFoundError):
            bundle.export(self.proto, other, self.root, self.root / "missing.jar")
        before = set(self.root.iterdir())
        with patch.object(bundle, "invoke"), patch.object(bundle, "verify_apk", return_value={
                "engine": {"arm64-v8a": {}, "x86_64": {}}}):
            with self.assertRaisesRegex(ValueError, "single arm64"):
                bundle.export(self.proto, other, self.root, self.proto)
        self.assertEqual(set(self.root.iterdir()), before)


if __name__ == "__main__":
    unittest.main()
