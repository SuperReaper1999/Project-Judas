"""Linux package-delta controls. See desktop_game_patch.py for real exports."""
import contextlib
import hashlib
import io
import subprocess
from unittest import mock
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import game_patch as patch


def game(root, namespace='a' * 64):
    for path in ('game-icon.png', 'engine/licenses/DejaVuSans.txt',
                 'Scenes/main.judas', 'engine/licenses/Judas.txt', 'engine/third_party/RUNTIME_NOTICES.txt',
                 'engine/assets/fonts/DejaVuSans.ttf', 'RUNTIME_REQUIREMENTS.txt', 'judas', 'Assets/a.js'):
        file = root / path
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(b'test')
    (root/'judas').chmod(0o755)
    (root/'judas-package.txt').write_text(f'JudasPackage 1\nproject "game.judasproj"\nsave-id "{namespace}"\n')
    (root/'game.judasproj').write_text(f'JudasProject 1\nstartup-scene "Scenes/main.judas"\nsave-identity "{namespace}"\n')
    digest = hashlib.sha256(b'test').hexdigest()
    build = dict(platform='Linux', architecture='x86_64', build_id='fixture')
    (root/'BUILD_PROVENANCE.json').write_text(json.dumps(dict(schema=1, exporter=build, runtime=build,
                                                               runtime_sha256=digest)))
    (root/'Assets/a.js.judasmeta').write_text('JudasAssetMeta 1\nid "abc"\ntype script\n')
    asset = dict(path='Assets/a.js', sha256=digest, bytes=4, id='abc', type='script')
    (root/'DEPENDENCIES.json').write_text(json.dumps(dict(version=1, included=[asset], auxiliary=[],
                                                          scenes=['Scenes/main.judas'])))


@unittest.skipUnless(sys.platform.startswith('linux'), 'Linux only')
class GamePatch(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.a, self.b, self.delta, self.out = (Path(tmp.name)/k for k in 'ABDO')
        game(self.a)
        game(self.b)
        (self.a/'LICENSE').write_text('old')
        (self.b/'COPYING').write_text('new')
        (self.b/'Scenes/main.judas').write_text('new')
        (self.b/'judas').chmod(0o750)
        self.b.chmod(0o700)
        (self.b/'Empty').mkdir()
        self.result = patch.run('create', self.a, self.b, self.delta)
        self.pin = self.result['patch']

    def stage(self):
        return patch.run('stage', self.a, self.delta, self.out, self.pin)

    def refused(self):
        with self.assertRaises((ValueError, KeyError, OSError)):
            self.stage()
        self.assertFalse(self.out.exists())
        self.assertFalse(list(self.out.parent.glob('.judas-delta-*')))

    def test_round_trip(self):
        before = patch.package(self.a)
        self.assertEqual(len(list((self.delta/'payload').iterdir())), 1)
        self.assertEqual(self.stage(), self.result)
        self.assertEqual(patch.package(self.out), patch.package(self.b))
        self.assertFalse((self.out/'LICENSE').exists())
        self.assertFalse((self.out/'judas').samefile(self.a/'judas'))
        self.assertEqual(before, patch.package(self.a))

    def test_changed_runtime_and_provenance(self):
        runtime = self.b/'judas'
        runtime.write_bytes(b'changed game')
        info = self.b/'BUILD_PROVENANCE.json'
        data = json.loads(info.read_text())
        data['runtime_sha256'] = hashlib.sha256(runtime.read_bytes()).hexdigest()
        info.write_text(json.dumps(data))
        self.delta = self.delta.parent/'changed'
        self.pin = patch.run('create', self.a, self.b, self.delta)['patch']
        self.stage()
        self.assertEqual(patch.package(self.out), patch.package(self.b))

    def test_incomplete_export(self):
        (self.b/'game-icon.png').unlink()
        with self.assertRaises(ValueError):
            patch.run('create', self.a, self.b, self.out)
        self.assertFalse(self.out.exists())

    def test_wrong_base(self):
        (self.a/'Scenes/main.judas').write_bytes(b'drift')
        self.refused()

    def test_modes_are_pinned(self):
        (self.a/'judas').chmod(0o700)
        self.refused()

    def test_payload_damage(self):
        blob = next((self.delta/'payload').iterdir())
        blob.write_bytes(b'bad')
        self.refused()
        blob.unlink()
        self.refused()
        blob.symlink_to(self.b/'COPYING')
        self.refused()

    def test_tamper_and_extra_file(self):
        self.pin = '0'*64
        self.refused()
        self.pin = self.result['patch']
        (self.delta/'extra').touch()
        self.refused()

    def test_invalid_paths_even_with_matching_pin(self):
        manifest = self.delta/'patch.json'
        original = manifest.read_bytes()
        for name in ('/escape', '../escape', 'a//b', 'a/../b', 'C:/file', 'x\\y',
                     'Saves/player.save', 'x\x00y', 'judas/file'):
            with self.subTest(name=name):
                data = json.loads(original)
                data['files'][name] = data['files']['COPYING']
                data['target'] = patch.identity(data['files'])
                manifest.write_bytes(patch.canonical(data))
                self.pin = patch.identity(data)
                self.refused()

    def test_foreign_game(self):
        game(self.b, 'b'*64)
        with self.assertRaisesRegex(ValueError, 'different game'):
            patch.run('create', self.a, self.b, self.out)

    def test_corrupt_export(self):
        for name in ('judas', 'Assets/a.js', 'Assets/a.js.judasmeta', 'BUILD_PROVENANCE.json'):
            file = self.b/name
            original = file.read_bytes()
            file.write_bytes(b'broken')
            with self.assertRaises(ValueError):
                patch.run('create', self.a, self.b, self.out)
            file.write_bytes(original)

    def test_save_link_and_special_file(self):
        (self.a/'Saves').mkdir()
        self.refused()
        (self.a/'Saves').rmdir()
        (self.a/'linked').symlink_to(self.b, target_is_directory=True)
        self.refused()
        (self.a/'linked').unlink()
        os.mkfifo(self.a/'pipe')
        self.refused()

    def test_no_overlap_or_overwrite(self):
        self.out.mkdir()
        with self.assertRaises(ValueError):
            self.stage()
        self.assertTrue(self.out.is_dir())
        self.out = self.a/'inside'
        self.refused()
        link = self.b.parent/'link'
        link.symlink_to(self.b, target_is_directory=True)
        self.out = link/'nested'
        self.refused()

    def prepare(self, output=None):
        project = self.a.parent/'source'
        project.mkdir(exist_ok=True)
        descriptor = project/'sample.judasproj'
        descriptor.touch()
        return patch.prepare(descriptor, self.a, output or self.out, Path('/sdk/judas_export'))

    def test_editor_prepare(self):
        def export(command, **kwargs):
            self.assertEqual(command[0], Path('/sdk/judas_export'))
            shutil.copytree(self.b, command[2])
            return subprocess.CompletedProcess(command, 0, b'warning [restore]\nExported temporary game')

        with mock.patch.object(patch.subprocess, 'run', side_effect=export), \
                contextlib.redirect_stdout(io.StringIO()) as log:
            self.prepare()
        self.assertIn(self.pin, log.getvalue())
        self.assertIn('warning [restore]', log.getvalue())
        self.assertIn('Removed (1): LICENSE', log.getvalue())
        self.assertEqual(patch.inventory(self.out), patch.inventory(self.delta))
        self.assertFalse(list(self.out.parent.glob('.judas-patch-export-*')))

    def test_editor_refuses_unsafe_locations_before_export(self):
        with mock.patch.object(patch.subprocess, 'run') as export:
            for out in (self.a, self.a/'patch', self.a.parent/'source/patch', self.b):
                with self.assertRaises(ValueError):
                    self.prepare(out)
            (self.a/'judas').write_bytes(b'corrupted')
            with self.assertRaises(ValueError):
                self.prepare()
            export.assert_not_called()

    def test_editor_failure_cleanup(self):
        def fail(command, **kwargs):
            command[2].mkdir()
            (command[2]/'partial').touch()
            return subprocess.CompletedProcess(command, 2, b'fixture refusal')

        with mock.patch.object(patch.subprocess, 'run', side_effect=fail):
            with self.assertRaisesRegex(ValueError, 'fixture refusal'):
                self.prepare()
        self.assertFalse(self.out.exists())
        self.assertFalse(list(self.out.parent.glob('.judas-patch-export-*')))
        self.assertTrue((self.a/'judas').is_file())


if __name__ == "__main__":
    unittest.main()
