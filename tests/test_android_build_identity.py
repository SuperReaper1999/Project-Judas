"""No Android SDK, device, network, native compilation or signing required."""
import copy
import contextlib
import io
import hashlib
import tempfile
from unittest.mock import patch
import sys
import unittest
from pathlib import Path
sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import build_android
from native_player import audit_native_link
from build_android import identity_differences, matching_identity, identity_mismatch_message, parse_args

class AndroidIdentityTests(unittest.TestCase):
    def setUp(self):
        self.alpha = dict(version='1.0.2-alpha.1', channel='Alpha', source_revision='abc',
                          source_tree='tree', source_dirty=False, source_fingerprint='fingerprint',
                          source_origin='git', source_untracked_count=0, source_untracked_fingerprint='empty')

    def test_unchanged_candidate(self):
        self.assertTrue(matching_identity(self.alpha, copy.deepcopy(self.alpha)))

    def test_channel_only_advice(self):
        native = dict(self.alpha, channel='Experimental')
        self.assertEqual(identity_differences(self.alpha, native), ['channel'])
        message = identity_mismatch_message('exporter', self.alpha, native)
        self.assertIn("desktop='Alpha', Android='Experimental'", message)
        self.assertIn('--channel Alpha', message)
        self.assertNotIn('rebuild mismatched tools', message)
        self.assertFalse(matching_identity(self.alpha, native))

    def test_all_required_fields_still_checked(self):
        for field in self.alpha:
            with self.subTest(field=field):
                changed = dict(self.alpha)
                del changed[field]
                self.assertFalse(matching_identity(self.alpha, changed))
                self.assertIn(field, identity_mismatch_message('exporter', self.alpha, changed))
                self.assertIn(field, identity_mismatch_message('exporter', changed, self.alpha))

    def test_combined_mismatch_not_hidden_by_channel(self):
        native = dict(self.alpha, channel='Experimental', source_revision='different')
        message = identity_mismatch_message('exporter', self.alpha, native)
        self.assertIn('source_revision', message)
        self.assertIn('--channel Alpha', message)
        self.assertIn('unchanged source/version', message)

    def test_real_builder_stops_before_native_build_with_actionable_advice(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            sdk, cache = root / 'sdk', root / 'cache'
            cache.mkdir()
            required = ['build-tools/36.0.0/' + tool for tool in
                        ('aapt2', 'd8', 'apksigner', 'zipalign')]
            required += ['platforms/android-36/android.jar',
                         'ndk/28.2.13676358/build/cmake/android.toolchain.cmake']
            for name in required:
                path = sdk / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.touch()
            args, parser = parse_args(['game.judasproj', '--output', str(root / 'game.apk'),
                                       '--sdk', str(sdk), '--cache', str(cache), '--abis', 'arm64-v8a'])
            native = dict(self.alpha, channel='Experimental')
            error = io.StringIO()
            unit = cache / 'JudasAndroidProject.cpp'
            unit.touch()
            def staged_source(options, build_cache, package):
                package.mkdir(exist_ok=True)
                (package / 'game.judasproj').write_text('JudasProject 1\nandroid-permissions ""\n')
                return unit
            with patch.object(build_android, 'prepare_native_scripts', side_effect=staged_source), \
                 patch.object(build_android, 'probe_identity', return_value=self.alpha), \
                 patch.object(build_android, 'identity', return_value=native), \
                 patch.object(build_android, 'run') as run, contextlib.redirect_stderr(error):
                with self.assertRaises(SystemExit) as caught:
                    build_android.build_apk(args, parser, {}, 'test JDK', sdk, cache)
            self.assertEqual(caught.exception.code, 2)
            self.assertIn('--channel Alpha', error.getvalue())
            self.assertIn("desktop='Alpha', Android='Experimental'", error.getvalue())
            self.assertEqual(run.call_count, 1)
            self.assertNotIn('--build', run.call_args.args[0])
            self.assertIn(f'-DJUDAS_ANDROID_NATIVE_UNIT:FILEPATH={unit}', run.call_args.args[0])
            self.assertFalse((root / 'game.apk').exists())

    def test_native_link_requires_registry_and_excludes_reference_inputs(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            link = root / 'player.map'
            for platform in ('Browser', 'Android'):
                unit = root / f'Judas{platform}Project.cpp'
                unit.write_bytes(b'registry')
                digest = hashlib.sha256(unit.read_bytes()).hexdigest()
                engine = b'libjudas_native_engine.a(ScriptSystem.cpp.o)\n'
                registry = unit.name.encode() + b'.o:(_ZN13JudasCompiled14projectModulesEv)\n'
                valid = engine + registry
                link.write_bytes(valid)
                self.assertEqual(audit_native_link(link, unit, digest), hashlib.sha256(valid).hexdigest())
                for bad in (engine, registry, engine + b'Other.o:(JudasCompiled14projectModules)',
                            valid + b'libjudas_quickjs.a(vm.o)', valid + b'JS_NewRuntime',
                            valid + b'libjudas_engine.a(App.o)'):
                    link.write_bytes(bad)
                    with self.assertRaises(ValueError):
                        audit_native_link(link, unit, digest)
                link.write_bytes(valid)
                unit.write_bytes(b'changed')
                with self.assertRaisesRegex(ValueError, 'changed'):
                    audit_native_link(link, unit, digest)
                link.unlink()

    def test_source_archive_contract(self):
        archive = {k: v for k, v in self.alpha.items() if not k.startswith('source_untracked')}
        archive['source_origin'] = 'archive'
        self.assertTrue(matching_identity(archive, dict(archive)))
        self.assertFalse(matching_identity(archive, self.alpha))

    def test_explicit_alpha_and_default_are_deliberate(self):
        args = ['game.judasproj', '--output', '/tmp/identity-only.apk']
        default, _ = parse_args(args)
        alpha, _ = parse_args(args + ['--channel', 'Alpha'])
        self.assertEqual(default.channel, 'Experimental')
        self.assertEqual(alpha.channel, 'Alpha')
        self.assertEqual(alpha.cache.parts[-1], 'Alpha')

    def test_native_scripts_use_staged_content_and_fail_closed(self):
        args = ['game.judasproj', '--output', 'game.apk']
        options, _ = parse_args(args)
        self.assertTrue(options.native_js)
        self.assertEqual(options, parse_args(args + ['--native-js'])[0])
        with tempfile.TemporaryDirectory() as tmp:
            cache = Path(tmp)
            package = cache / 'android-content'
            with patch.object(build_android, 'run') as run:
                unit = build_android.prepare_native_scripts(options, cache, package)
                export, emit = [call.args[0] for call in run.call_args_list]
                self.assertEqual(export, [options.exporter.resolve(), '--stage-content',
                                          options.project.resolve(), package, options.desktop_runtime.resolve()])
                self.assertEqual(emit[2:], [package / 'game.judasproj', unit,
                                            options.exporter.resolve()])
                run.side_effect = [None, RuntimeError('unsupported script')]
                with self.assertRaisesRegex(RuntimeError, 'unsupported script'):
                    build_android.prepare_native_scripts(options, cache, package)
                self.assertEqual(run.call_count, 4)


if __name__ == '__main__':
    unittest.main()
