import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import workspace_storage as storage


class StorageTests(unittest.TestCase):
    def test_reviewed_module_and_license_are_pinned(self):
        directory = storage.BUNDLED_CORE.parent
        provenance = json.loads((directory / 'PROVENANCE.json').read_text())
        self.assertEqual(provenance['selected_license'], 'MIT')
        self.assertRegex(provenance['commit'], r'^[a-f0-9]{40}$')
        self.assertEqual(set(provenance['sha256']), {'agent_storage_guard.py', 'LICENSE'})
        self.assertEqual(provenance['sha256']['agent_storage_guard.py'], storage.CORE_SHA256)
        for name, digest in provenance['sha256'].items():
            path = directory / name
            self.assertFalse(path.is_symlink())
            self.assertEqual(hashlib.sha256(path.read_bytes()).hexdigest(), digest)

    def test_policy_and_separate_capture_ceiling(self):
        policy = json.loads(storage.POLICY.read_text())
        self.assertEqual(policy['directory_limits_bytes'], {'.cache': 14 << 30, 'build': 23 << 30})
        self.assertEqual(policy['total_limit_bytes'], 31 << 30)
        self.assertEqual(policy['capture_limit_bytes'], 256 << 20)

    def test_explicit_single_root_fixture_cannot_weaken_installed_policy(self):
        from unittest.mock import patch
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            one = dict(directory_limits_bytes={'build': 65536}, total_limit_bytes=65536)
            self.assertEqual(storage.check(root, one)['build']['allocated_bytes'], 0)
            policy = root / 'storage-policy.json'
            policy.write_text(json.dumps(one))
            with patch.object(storage, 'POLICY', policy), self.assertRaises(ValueError):
                storage.check(root)

    def test_shared_inode_is_charged_once_in_each_root(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cache, build = root / '.cache', root / 'build'
            cache.mkdir()
            build.mkdir()
            data = cache / 'unique'
            data.write_bytes(b'x' * 8192)
            os.link(data, cache / 'alias')
            os.link(data, build / 'alias')
            total = storage.usage(cache) + storage.usage(build)
            policy = dict(directory_limits_bytes={'.cache': 100000, 'build': 100000},
                          total_limit_bytes=total + 1)
            result = storage.check(root, policy)
            self.assertEqual(result, {
                name: {'allocated_bytes': storage.usage(root / name), 'limit_bytes': 100000}
                for name in ('.cache', 'build')})
            policy['total_limit_bytes'] = total
            with self.assertRaisesRegex(ValueError, 'Combined'):
                storage.check(root, policy)
            self.assertEqual(data.read_bytes(), b'x' * 8192)

    def test_cli_keeps_project_cwd_status_and_fails_closed(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            tools = root / 'tools'
            tools.mkdir()
            script = tools / 'workspace_storage.py'
            shutil.copyfile(storage.__file__, script)
            home = root / 'empty home'
            home.mkdir()
            env = dict(os.environ, HOME=str(home))
            env.pop('AGENT_STORAGE_GUARD_PATH', None)
            bundled = root / storage.BUNDLED_CORE.relative_to(storage.ROOT)
            bundled.parent.mkdir(parents=True)
            policy = dict(directory_limits_bytes={'.cache': 100000, 'build': 32768},
                          total_limit_bytes=120000)
            (tools / 'storage-policy.json').write_text(json.dumps(policy))

            def run(program, **extra):
                return subprocess.run([sys.executable, '-B', script, 'run', '--', sys.executable,
                                       '-c', program], cwd=tools, env={**env, **extra},
                                      capture_output=True, text=True, timeout=8)

            probe = "open('launched', 'w').close()"
            self.assertEqual(run(probe).returncode, 2)
            bundled.write_text("open('unverified', 'w').close()")
            self.assertEqual(run(probe).returncode, 2)
            shutil.copyfile(storage.BUNDLED_CORE, bundled)
            ok = run('import os; print(os.getcwd()); raise SystemExit(17)')
            self.assertEqual(ok.returncode, 17, ok.stdout + ok.stderr)
            self.assertEqual(ok.stdout.strip(), str(root))
            bad = root / 'wrong-guard.py'
            bad.write_text("open('unverified', 'w').close()")
            for path in (root / 'missing', bad, Path('relative.py')):
                refused = run(probe, AGENT_STORAGE_GUARD_PATH=str(path))
                self.assertEqual(refused.returncode, 2)
                self.assertIn('AgentStorageGuard', refused.stdout)
                self.assertFalse((root / 'launched').exists())
                self.assertFalse((root / 'unverified').exists())
                self.assertFalse((tools / 'unverified').exists())
            installed = home / '.local/share/agent-storage-guard/agent_storage_guard.py'
            installed.parent.mkdir(parents=True)
            installed.symlink_to(root / 'missing')
            self.assertEqual(run(probe).returncode, 2)
            self.assertFalse((root / 'launched').exists())
            self.assertEqual(run('pass', AGENT_STORAGE_GUARD_PATH=str(bundled)).returncode, 0)
            installed.unlink()
            shutil.copyfile(storage.BUNDLED_CORE, installed)
            short = run("import os; os.mkdir('build'); open('build/output','wb').write(b'x'*65536)")
            self.assertEqual(short.returncode, 2)
            self.assertIn('nothing was deleted', short.stdout)
            self.assertEqual(run("open('launched','w').close()").returncode, 2)
            self.assertFalse((root / 'launched').exists())
            self.assertEqual((root / 'build/output').stat().st_size, 65536)

    def test_budget_failure_preserves_content(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / '.cache').mkdir()
            payload = root / '.cache' / 'unique-source.cpp'
            payload.write_bytes(b'x' * 8192)
            policy = dict(directory_limits_bytes={'.cache': 1, 'build': 100000}, total_limit_bytes=100000)
            with self.assertRaises(ValueError):
                storage.check(root, policy)
            self.assertEqual(payload.read_bytes(), b'x' * 8192)

    def test_symlink_root_is_rejected_without_touching_target(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'outside').mkdir()
            (root / '.cache').symlink_to(root / 'outside', target_is_directory=True)
            with self.assertRaises(ValueError):
                storage.check(root)
            self.assertTrue((root / 'outside').is_dir())

    def test_nested_symlink_is_not_traversed_and_hardlink_counted_once(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'data').mkdir()
            (root / 'outside').mkdir()
            (root / 'outside' / 'large').write_bytes(b'x' * 65536)
            payload = root / 'data' / 'file'
            payload.write_bytes(b'x' * 8192)
            before = storage.usage(root / 'data')
            os.link(payload, root / 'data' / 'alias')
            (root / 'data' / 'external').symlink_to(root / 'outside', target_is_directory=True)
            self.assertLess(storage.usage(root / 'data') - before, 8192)

    def test_refuses_policy_path_escape(self):
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaises(ValueError):
                storage.check(Path(tmp), dict(directory_limits_bytes={'../outside': 10}, total_limit_bytes=10))

    def test_monitor_stops_producer_on_budget(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            command = [sys.executable, '-c',
                       "from pathlib import Path; import time; Path('.cache').mkdir(); "
                       "Path('.cache/owned').write_bytes(b'x'*65536); time.sleep(20)"]
            from unittest.mock import patch
            original = storage.check
            policy = dict(directory_limits_bytes={'.cache': 32768, 'build': 100000}, total_limit_bytes=100000)
            with patch.object(storage, 'check', side_effect=lambda r: original(r, policy)):
                with self.assertRaises(ValueError):
                    storage.run(command, root, interval=.05)
            self.assertTrue((root / '.cache' / 'owned').exists())


if __name__ == '__main__':
    unittest.main()
