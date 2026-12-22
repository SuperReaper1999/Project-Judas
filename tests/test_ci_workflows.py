import ast
import json
import copy
import fnmatch
import importlib.util
from pathlib import Path
import re
import shlex
import unittest
import tempfile
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('promotion', ROOT/'scripts/check_ci_promotion.py')
promotion = importlib.util.module_from_spec(spec)
spec.loader.exec_module(promotion)


def path_patterns(workflow, key):
    # These workflow fields are quoted flow sequences, valid YAML and Python
    # string lists. No hosted YAML parser dependency is needed for this policy.
    text = (ROOT/'.github/workflows'/workflow).read_text(encoding='utf-8')
    match = re.search(r'^\s+'+key+r':\s*(\[[\s\S]*?\])', text, re.MULTILINE)
    if not match:
        raise AssertionError('Missing quoted path policy: '+workflow+'/'+key)
    return ast.literal_eval(match.group(1))


class CompilerCachePolicy(unittest.TestCase):
    def test_native_fixture_source_paths_are_not_rewritten(self):
        # Source-relative project/font fixtures must work from isolated test cwd.
        for name in ('prealpha.yml', 'linux-release-candidate.yml'):
            text = (ROOT/'.github/workflows'/name).read_text(encoding='utf-8')
            self.assertNotIn('CCACHE_BASEDIR:', text, name)


class Promotion(unittest.TestCase):
    def setUp(self):
        self.repository = 'owner/engine'
        self.revision = 'a'*40
        self.run = dict(head_sha=self.revision, status='completed', conclusion='success',
                        head_repository={'full_name': self.repository},
                        head_branch='Experimental', event='workflow_dispatch',
                        path='.github/workflows/linux-release-candidate.yml')
        self.jobs = [dict(name=n, status='completed', conclusion='success')
                     for n in ('linux',)]
        self.jobs[0]['steps'] = [dict(name=step, status='completed', conclusion='success')
                                 for step in promotion.REQUIRED_STEPS]

    def test_old_open_gl_only_or_skipped_dual_backend_step_is_not_proof(self):
        self.assertFalse(self.accepted(jobs=[{**self.jobs[0], 'steps': []}]))
        jobs = copy.deepcopy(self.jobs)
        jobs[0]['steps'][1]['conclusion'] = 'skipped'
        self.assertFalse(self.accepted(jobs=jobs))

    def accepted(self, run=None, jobs=None):
        return promotion.qualifies(self.run if run is None else run, self.jobs if jobs is None else jobs,
                                   self.repository, self.revision)

    def test_routine_channel_jobs_are_not_release_qualification(self):
        run=dict(self.run, path='.github/workflows/prealpha.yml', event='push')
        self.assertFalse(self.accepted(run=run))

    def test_missing_skipped_failed_or_incomplete_channels_are_not_proof(self):
        self.assertFalse(self.accepted(jobs=[]))
        self.assertFalse(self.accepted(jobs=self.jobs + [dict(name="windows", status="completed", conclusion="success")]))
        for field, value in [('conclusion', 'skipped'), ('conclusion', 'failure'), ('status', 'in_progress')]:
            jobs = copy.deepcopy(self.jobs);jobs[0][field] = value
            self.assertFalse(self.accepted(jobs=jobs))
        self.assertFalse(self.accepted(jobs=[dict(name='tooling', status='completed', conclusion='success')]))

    def test_other_source_repository_event_branch_or_workflow_is_rejected(self):
        for key, value in [('head_sha', 'b'*40), ('head_repository', {'full_name': 'other/engine'}),
                           ('conclusion', 'failure'), ('head_branch', 'main'),
                           ('event', 'pull_request'), ('path', '.github/workflows/ci-tooling.yml')]:
            run = copy.deepcopy(self.run);run[key] = value
            self.assertFalse(self.accepted(run=run))

    def test_only_explicit_maintenance_dispatch(self):
        run = dict(self.run, head_branch='release/2.4')
        self.assertTrue(self.accepted(run=run))
        for overrides in (dict(event='push'), dict(head_branch='release/2.5'),
                          dict(head_branch='release/2.4/dev'), dict(head_sha='b'*40),
                          dict(head_repository={'full_name': 'fork/engine'})):
            self.assertFalse(self.accepted(run=dict(run, **overrides)))
        legacy = copy.deepcopy(self.jobs)
        legacy[0]['steps'][0]['name'] = 'Verify exact Experimental checkout'
        self.assertTrue(self.accepted(jobs=legacy))
        self.assertFalse(self.accepted(run=run, jobs=legacy))

    def test_linux_candidate_accepts_manual_or_workflow_bootstrap_push(self):
        self.assertTrue(self.accepted())
        self.assertTrue(self.accepted(run=dict(self.run, event='push')))
        self.assertFalse(self.accepted(run=dict(self.run, event='pull_request')))
        self.assertFalse(self.accepted(run=dict(self.run, path='.github/workflows/release-candidate.yml')))


class Routing(unittest.TestCase):
    def test_candidate_dispatch_is_pinned_to_a_trusted_ref(self):
        workflow = (ROOT/'.github/workflows/linux-release-candidate.yml').read_text()
        self.assertNotIn('  push:', workflow)
        self.assertIn('github.actor == github.repository_owner', workflow)
        self.assertEqual(re.findall(r"github.ref == '([^']+)'", workflow),
                         ['refs/heads/Experimental', 'refs/heads/release/2.4'])
        self.assertIn('ref: ${{ github.sha }}', workflow)
        self.assertIn('test "$(git rev-parse HEAD)" = "$CANDIDATE"', workflow)

    def test_release_freezes_strict_source_before_running_qualification(self):
        workflow=(ROOT/'.github/workflows/linux-release-candidate.yml').read_text(encoding='utf-8')
        self.assertLess(workflow.index('Snapshot exact tracked source'),workflow.index('scripts/qualify_m100.py'))
        self.assertEqual(workflow.count('python3 tools/package_source.py'),1)
        self.assertNotIn('--allow-untracked',workflow)
        self.assertIn('git diff --exit-code HEAD',workflow)

    def test_alpha_candidate_uses_dual_backend_and_all_proof_steps(self):
        workflow=(ROOT/'.github/workflows/linux-release-candidate.yml').read_text(encoding='utf-8')
        for step in promotion.REQUIRED_STEPS:
            self.assertIn('- name: '+step+'\n', workflow)
        for fragment in ('-DJUDAS_VULKAN=ON','build/linux-vulkan-sdk',
                         'test "$CANDIDATE" = "$GITHUB_SHA"', '--vulkan --alpha-v2',
                         '--tmpfs "$GITHUB_WORKSPACE"', 'linux-sdk.tar.gz.sha256'):
            self.assertIn(fragment,workflow)

    def test_vulkan_skips_only_documentation_pushes(self):
        workflow = (ROOT / '.github/workflows/linux-vulkan.yml').read_text(encoding='utf-8')
        triggers = workflow.split('\non:\n', 1)[1].split('\n\n', 1)[0]
        push, other = triggers.split('  pull_request:', 1)
        self.assertIn('branches: [Experimental]', push)
        self.assertIn('branches: [Experimental]', other)
        self.assertIn('  workflow_dispatch:', other)
        self.assertNotIn('paths', other)
        self.assertIn('paths-ignore:', push)
        self.assertEqual(path_patterns('linux-vulkan.yml', 'paths-ignore'),
                         ['docs/**/*.md', 'docs/RELEASE_STATUS.json'])

    def test_vulkan_build_covers_each_selected_gate(self):
        manifest = json.loads((ROOT / 'tools/validation/suites.json').read_text(encoding='utf-8'))
        targets = {e['name']: e['target'] for e in manifest['tests']}
        for path in ('linux-vulkan.yml', 'linux-release-candidate.yml'):
            with self.subTest(path=path):
                workflow = (ROOT / '.github/workflows' / path).read_text(encoding='utf-8')
                selected = set(re.findall(r'--test ([\w-]+)', workflow))
                self.assertTrue(selected)
                self.assertEqual({targets[name] for name in selected}, set(re.findall(r'judas_\w+_tests\b', workflow)))

    def test_vulkan_compiles_the_game_and_builds_the_full_registry(self):
        workflow = (ROOT / '.github/workflows/linux-vulkan.yml').read_text(encoding='utf-8')
        commands = [shlex.split(line) for line in workflow.replace('\\\n', ' ').splitlines()
                    if 'judas_export' in line or 'qualify_native_suite.py' in line]
        export, suite = commands
        self.assertEqual(export, ['$sdk/judas_export', '$RUNNER_TEMP/hair-project/hair_fur_lab.judasproj',
                                  '$RUNNER_TEMP/hair-export'])
        self.assertIn('tools/workspace_storage.py', suite)
        self.assertIn('projects/native_delivery/Tests/qualify_native_suite.py', suite)
        self.assertIn('--temporary-binaries', suite)
        self.assertNotIn('--routine', suite)

    def test_native_and_unknown_inputs_still_require_native_validation(self):
        ignored = path_patterns('prealpha.yml', 'paths-ignore')
        for name in ('src/PhysicsWorld.h', 'src/RendererWeather.inl', 'CMakeLists.txt',
                     'cmake/Physics.cmake', 'tools/package_sdk.py', 'tools/validation/suites.json',
                     'docs/judas.d.ts', 'tests/NativeTests.cpp', 'tests/fixtures/input.json',
                     'projects/game/Assets/player.js', 'tools/build_android.py',
                     'tests/test_android_orientation.py',
                     'platform/android/java/org/projectjudas/runtime/JudasActivity.java',
                     'unknown/future-file'):
            self.assertFalse(any(fnmatch.fnmatchcase(name, p) for p in ignored), name)

    def test_tooling_exclusions_have_a_lightweight_validation_route(self):
        ignored = path_patterns('prealpha.yml', 'paths-ignore')
        tooling = path_patterns('ci-tooling.yml', 'paths')
        docs = {'docs/evidence/**', 'docs/**/*.md', 'docs/*.txt', '*.md'}
        # Every native-gate exclusion needs a lightweight route. Tooling may
        # additionally cover native inputs; that overlap must not disable gates.
        self.assertLessEqual(set(ignored)-docs, set(tooling))
        for name in ('scripts/qualify_m100.py', 'tools/package_source.py', 'tests/test_release_packaging.py',
                     '.github/workflows/linux-release-candidate.yml', '.gitignore'):
            self.assertTrue(any(fnmatch.fnmatchcase(name, p) for p in ignored))
            self.assertTrue(any(fnmatch.fnmatchcase(name, p) for p in tooling))

    def test_android_inputs_receive_both_tooling_and_native_validation(self):
        ignored = path_patterns('prealpha.yml', 'paths-ignore')
        tooling = path_patterns('ci-tooling.yml', 'paths')
        for name in ('tools/build_android.py', 'tools/verify_android.py', 'tools/native_player.py',
                     'tests/test_android_orientation.py',
                     'platform/android/java/org/projectjudas/runtime/JudasActivity.java'):
            self.assertTrue(any(fnmatch.fnmatchcase(name, p) for p in tooling), name)
            self.assertFalse(any(fnmatch.fnmatchcase(name, p) for p in ignored), name)

    def assert_mutated_route_rejected(self, workflow, old, new, validator):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory); destination = root/'.github/workflows'
            destination.mkdir(parents=True)
            for name in ('prealpha.yml', 'ci-tooling.yml'):
                text = (ROOT/'.github/workflows'/name).read_text(encoding='utf-8')
                if name == workflow:
                    self.assertIn(old, text)
                    text = text.replace(old, new, 1)
                (destination/name).write_text(text, encoding='utf-8')
            with patch.dict(globals(), ROOT=root), self.assertRaises(AssertionError):
                validator()

    def test_missing_lightweight_route_is_rejected(self):
        self.assert_mutated_route_rejected('ci-tooling.yml', "'tools/package_source.py',", '',
            self.test_tooling_exclusions_have_a_lightweight_validation_route)

    def test_excluding_android_native_validation_is_rejected(self):
        self.assert_mutated_route_rejected('prealpha.yml', "'scripts/check_ci_promotion.py',",
            "'tools/build_android.py', 'scripts/check_ci_promotion.py',",
            self.test_android_inputs_receive_both_tooling_and_native_validation)


if __name__ == '__main__':
    unittest.main()
