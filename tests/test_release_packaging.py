import argparse
import copy
import hashlib
import json
import io
import os
import shutil
import subprocess
import tarfile
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
import package_sdk
import package_source
import prepare_release
import publish_release
import assemble_release_run
sys.path.insert(0,str(ROOT/'scripts'))
import qualify_m100
import qualify_sdk
from prealpha_sdk_readonly_checks import compiler_fixture


def sdk(path,platform,vulkan=True):
    path.mkdir();(path/'packaging').mkdir()
    version=json.loads((ROOT/'engine-version.json').read_text())
    build=dict(**version,channel='Alpha',build_id='fixture-only',source_revision='a'*40,
        source_tree='b'*40,source_dirty=False,source_fingerprint='c'*64,source_untracked_count=0,
        source_untracked_fingerprint=hashlib.sha256(b'').hexdigest(),source_origin='git',
        platform=platform,architecture='x86_64',configuration='Release',compiler='fixture',compiler_version='fixture',vulkan=vulkan)
    if vulkan:
        notices=path/package_sdk.VULKAN_NOTICES
        notices.mkdir(parents=True)
        components={name:{'version':'1','source':name,'licence':name+'.txt'}
                    for name in ('glslang','spirv-tools')}
        for value in components.values():
            (notices/value['licence']).write_text('Fixture licence text')
        (notices/'PROVENANCE.json').write_text(json.dumps({'schema':1,'components':components}))
    (path/'engine-version.json').write_text(json.dumps(version));(path/'BUILD_INFO.json').write_text(json.dumps(build))
    (path/('judas.exe' if platform=='Windows' else 'judas')).write_text('Fixture, not a native executable')
    (path/'packaging/sdk-inventory.json').write_text(json.dumps(dict(schema=1,tools=['judas'],windows_tools=[],files=['engine-version.json'],directories=[],current_markdown='docs')))
    if platform=='Linux':compiler_fixture(path)
    records=package_sdk.file_records(path)
    manifest=dict(schema=1,kind='judas-native-sdk',build=build,tools=['judas.exe' if platform=='Windows' else 'judas'],files=records,preset='release')
    (path/package_sdk.MANIFEST).write_text(json.dumps(manifest))
    (path/package_sdk.CHECKSUMS).write_text(''.join(r['sha256']+'  '+r['path']+'\n' for r in records)+package_sdk.digest(path/package_sdk.MANIFEST)+'  '+package_sdk.MANIFEST+'\n')


class InstalledDocumentation(unittest.TestCase):
    def test_stage_and_recheck_all_markdown(self):
        with tempfile.TemporaryDirectory() as work:
            root = Path(work)
            sdk = root / 'sdk'
            sample = sdk / 'projects/example/README.md'
            sample.parent.mkdir(parents=True)
            (sdk / 'README.md').write_text('[Sample](projects/example/README.md)')
            (sdk / 'kit').mkdir()
            (sdk / 'kit/demo.c').touch()
            source = root / 'source'
            (source / 'tools').mkdir(parents=True)
            (source / 'tools/demo.c').touch()
            (source / 'tools/reference guide.md').touch()
            untouched = ('[Home](../../README.md) [Here](#here) [Web](https://example.org)\n'
                         '<!-- [skip](absent) --> `[skip](absent)`\n'
                         '```md\n[skip](absent)\n```\n')
            sample.write_text(untouched + '[Two\nlines](../../tools/reference%20guide.md?v=1#here "title")\n'
                              '[dir]: <../../tools/>\n![Kit](../../tools/demo.c)\n')
            sha = 'b' * 40
            args = sdk, source, sha, {'kit/demo.c': 'tools/demo.c'}
            package_sdk.documentation_links(*args)
            repo = 'https://github.com/SuperReaper1999/Project-Judas'
            self.assertEqual(sample.read_text(), untouched +
                             f'[Two\nlines]({repo}/blob/{sha}/tools/reference%20guide.md?v=1#here "title")\n'
                             f'[dir]: <{repo}/tree/{sha}/tools>\n![Kit](../../kit/demo.c)\n')
            records = package_sdk.file_records(sdk)
            package_sdk.documentation_links(*args)
            package_sdk.documentation_links(sdk)
            self.assertEqual(package_sdk.file_records(sdk), records)
            (sdk / 'kit/demo.c').unlink()
            with self.assertRaisesRegex(ValueError, 'kit/demo.c'):
                package_sdk.documentation_links(sdk)
            for bad in ('../../tools/absent', '../../../source/tools', '/tmp'):
                sample.write_text(f'[missing]({bad})')
                with self.assertRaisesRegex(ValueError, 'unresolved SDK'):
                    package_sdk.documentation_links(*args)
            sample.write_text('[dir](../../tools)')
            with self.assertRaisesRegex(ValueError, 'full source revision'):
                package_sdk.documentation_links(sdk, source, 'main')

    def test_reduced_source_includes_linked_guides_only(self):
        for name in package_source.REFERENCE_GUIDES:
            self.assertTrue((ROOT / name).is_file())
            self.assertTrue(package_source.selected(name, 'engine'))
            self.assertFalse(package_source.selected(str(Path(name).with_name('example.judasproj')), 'engine'))


class ReleaseNotes(unittest.TestCase):
    def test_renatus_folds_stay_out_of_the_legacy_feed(self):
        notes = (ROOT / 'docs/EDITOR_RENATUS.md').read_text(encoding='utf-8')
        brief = prepare_release.update_notes(notes)
        self.assertTrue(0 < len(brief) <= 180)
        self.assertNotIn('<', brief)
        self.assertIn(brief, notes.partition('<details>')[0])
        self.assertIn('Known limits', notes.partition('<details>')[0])
        self.assertGreater(notes.count('<details>'), 0)
        self.assertEqual(notes.count('<details>'), notes.count('</details>'))
        self.assertEqual(brief, prepare_release.update_notes(notes.replace(
            '</details>', 'More editor detail. ' * 500 + '</details>')))


    def test_unmarked_update_notes_preserve_text_and_respect_the_utf8_limit(self):
        self.assertEqual(prepare_release.update_notes('A short update.'), 'A short update.')
        self.assertEqual(prepare_release.update_notes('x' * 8191 + 'é'), 'x' * 8191)
        self.assertEqual(prepare_release.update_notes('x' * 8190 + 'é!'), 'x' * 8190 + 'é')

    def test_incomplete_or_ambiguous_summary_cannot_revert_to_long_notes(self):
        start = '<!-- judas-update-summary:start -->'
        end = '<!-- judas-update-summary:end -->'
        self.assertEqual(prepare_release.update_notes(start + 'x' * 180 + end), 'x' * 180)
        for body in (start, end, end + start, start + '  ' + end, (start + 'Brief' + end) * 2,
                     start + 'x' * 181 + end, start + 'Text <!-- judas-update-summary -->' + end):
            with self.subTest(body=body), self.assertRaisesRegex(ValueError, 'update summary'):
                prepare_release.update_notes(body)

    def test_23_update_uses_one_short_paragraph(self):
        notes = (ROOT / 'docs/ALPHA_V2_3_0_NOTES.md').read_text(encoding='utf-8')
        brief = prepare_release.update_notes(notes)
        self.assertLessEqual(len(brief), 180)
        self.assertEqual(brief.splitlines(), [brief])
        self.assertNotIn('<!--', brief)

    def test_patch_uses_its_own_curated_notes(self):
        with tempfile.TemporaryDirectory() as temporary:
            root=Path(temporary);(root/'docs').mkdir()
            first=root/'docs/ALPHA_V1_0_0_NOTES.md';first.write_text('First release')
            patch_notes=root/'docs/ALPHA_V1_0_1_NOTES.md';patch_notes.write_text('Patch release')
            self.assertEqual(assemble_release_run.release_notes(root,{'version':'1.0.1-alpha.1','channel':'Alpha'}),patch_notes)
            self.assertEqual(assemble_release_run.release_notes(root,{'version':'1.0.0-alpha.1','channel':'Alpha'}),first)
            with self.assertRaises(ValueError):
                assemble_release_run.release_notes(root,{'version':'1.0.2-alpha.1','channel':'Alpha'})


class QualificationScope(unittest.TestCase):
    def test_alpha_replays_are_additional_to_the_complete_registry(self):
        manifest = json.loads((ROOT/'tools/validation/suites.json').read_text())
        tests = qualify_m100.qualification_tests(manifest)
        replays = qualify_m100.release_replays(tests)
        self.assertEqual({t['name'] for t in replays}, qualify_m100.RELEASE_REPLAYS)
        with self.assertRaisesRegex(ValueError, 'producer'):
            qualify_m100.release_replays([t for t in tests if t['name'] != 'ccd-scheduling'])
        identity = {'channel': 'Alpha', 'source_revision': 'a'*40}
        rows = {'prealpha.' + t['name']: dict(passed=True, target=t['target'], receipt='RESULTS.json')
                for t in tests}
        rows['prealpha.gate-registration'] = dict(passed=True)
        report = dict(source=identity, registered=len(rows), tests=rows, passed=True)
        qualify_m100.verify_registry(report, tests, identity)
        with self.assertRaises(ValueError):
            qualify_m100.verify_registry(report, tests, dict(identity, source_revision='b'*40))
        outside = next(t for t in tests if t not in replays)
        name = 'prealpha.' + outside['name']
        for bad in ({}, {'passed': False}, {'target': 'wrong_binary'}, {'receipt': ''}):
            changed = copy.deepcopy(report)
            if not bad:
                del changed['tests'][name]
                changed['registered'] -= 1
            else:
                changed['tests'][name].update(bad)
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                qualify_m100.verify_registry(changed, tests, identity)

    def test_compiled_export_requires_matching_receipts_and_a_fixed_player(self):
        with tempfile.TemporaryDirectory() as tmp:
            sdk_root = Path(tmp)
            package = sdk_root / 'game'
            package.mkdir()
            name = 'judas.exe' if os.name == 'nt' else 'judas'
            (sdk_root / name).write_bytes(b'authoring host')
            game = package / name
            game.write_bytes((sdk_root / name).read_bytes())
            qualify_sdk.verify_export_player(sdk_root, package, False)
            game.write_bytes(b'compiled game')
            with self.assertRaisesRegex(ValueError, 'differs from SDK'):
                qualify_sdk.verify_export_player(sdk_root, package, False)
            build = {'build_id': 'compiled-native-test'}
            (sdk_root / 'BUILD_INFO.json').write_text(json.dumps(build))
            provenance = dict(exporter=build, runtime=build, runtime_sha256=package_sdk.digest(game))
            receipt = package / 'BUILD_PROVENANCE.json'
            receipt.write_text(json.dumps(provenance))
            registry = 'JudasCompiled::projectModules()'
            with patch.object(qualify_sdk.subprocess, 'check_output', return_value=registry):
                qualify_sdk.verify_export_player(sdk_root, package, True)
            for symbol in ('', registry + ' JS_NewRuntime', registry + ' EnableNativePlay'):
                with patch.object(qualify_sdk.subprocess, 'check_output', return_value=symbol):
                    with self.assertRaisesRegex(ValueError, 'fixed script registry'):
                        qualify_sdk.verify_export_player(sdk_root, package, True)
            for key in provenance:
                receipt.write_text(json.dumps(dict(provenance, **{key: 'stale'})))
                with self.assertRaisesRegex(ValueError, 'player receipt'):
                    qualify_sdk.verify_export_player(sdk_root, package, True)
            game.write_bytes((sdk_root / name).read_bytes())
            receipt.write_text(json.dumps(dict(provenance, runtime_sha256=package_sdk.digest(game))))
            with self.assertRaisesRegex(ValueError, 'player receipt'):
                qualify_sdk.verify_export_player(sdk_root, package, True)

    def test_learning_projects_follow_inventory_without_selecting_other_games(self):
        spec=json.loads((ROOT/'packaging/sdk-inventory.json').read_text())
        spec['directories'].append('projects/future_workshop')
        selected=package_source.learning_projects(spec)
        self.assertTrue(package_source.selected('projects/future_workshop/Scenes/main.judas','engine',selected))
        self.assertFalse(package_source.selected('projects/future_workshop/Saves/player.judasstate','engine',selected))
        self.assertFalse(package_source.selected('projects/lunar_island/private.js','engine',selected))
        for invalid in ('projects', 'projects/../private', 'projects/name/Assets'):
            with self.subTest(path=invalid),self.assertRaises(ValueError):
                package_source.learning_projects({'directories':[invalid]})

    def test_source_archive_includes_desktop_audit_and_qualification(self):
        for name in ("audit_desktop.py", "compiled_matrix.py", "player_trace.py", "qualify_native_suite.py"):
            script = "projects/native_delivery/Tests/" + name
            self.assertTrue((ROOT / script).is_file() and package_source.selected(script, "engine"), script)

    def test_storage_guard_is_source_only(self):
        spec = json.loads((ROOT / 'packaging/sdk-inventory.json').read_text())
        for name in ('tools/workspace_storage.py', 'tools/storage-policy.json',
                     'third_party/agent_storage_guard/agent_storage_guard.py',
                     'third_party/agent_storage_guard/LICENSE',
                     'third_party/agent_storage_guard/PROVENANCE.json'):
            self.assertTrue((ROOT / name).is_file() and package_source.selected(name, 'engine'), name)
            self.assertNotIn(name, spec['files'])
            self.assertFalse(any(Path(name).is_relative_to(folder) for folder in spec['directories']), name)

    def test_source_archive_uses_its_own_committed_inventory(self):
        with tempfile.TemporaryDirectory() as temporary:
            root=Path(temporary);source=root/'source';source.mkdir()
            files={'engine-version.json':(ROOT/'engine-version.json').read_text(),
                   'packaging/sdk-inventory.json':json.dumps({'directories':['projects/fixture_workshop']}),
                   'projects/fixture_workshop/Scenes/main.judas':'fixture scene',
                   'projects/fixture_workshop/Saves/private.judasstate':'private save',
                   'projects/lunar_island/private.js':'unrelated game'}
            for name,text in files.items():
                path=source/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_text(text)
            def git(*args):
                subprocess.run(['git','-C',str(source),*args],check=True,capture_output=True)
            git('init');git('add','engine-version.json','packaging','projects')
            git('-c','user.name=Qualification','-c','user.email=fixture@example.invalid',
                '-c','commit.gpgsign=false','commit','-m','fixture')
            args=argparse.Namespace(source=source,output=root/'source.tar.gz',replace=False,
                profile='engine',channel='Experimental',allow_untracked=False)
            package_source.archive(args)
            with tarfile.open(args.output) as archive:
                names=set(archive.getnames())
            self.assertIn('projects/fixture_workshop/Scenes/main.judas',names)
            self.assertNotIn('projects/fixture_workshop/Saves/private.judasstate',names)
            self.assertNotIn('projects/lunar_island/private.js',names)

    def test_source_archive_retains_sdk_examples_and_ui_gate_projects(self):
        inventory=json.loads((ROOT/'packaging/sdk-inventory.json').read_text())
        manifest=json.loads((ROOT/'tools/validation/suites.json').read_text())
        projects=[]
        for directory in inventory['directories']+inventory.get('source_only_projects',[]):
            if directory.startswith('projects/'):
                fixtures=list((ROOT/directory).rglob('*.judasproj'))
                self.assertTrue(fixtures,directory)
                projects.extend(path.relative_to(ROOT).as_posix() for path in fixtures)
        for name in ('ui-menu-workflow',):
            entry=next(case for case in manifest['tests'] if case['name']==name)
            project,=[argument for argument in entry['args'] if argument.endswith('.judasproj')]
            self.assertTrue(project.startswith('{root}/'),name)
            projects.append(project.removeprefix('{root}/'))
        for project in projects:
            with self.subTest(project=project):
                self.assertTrue((ROOT/project).is_file())
                self.assertTrue(package_source.selected(project,'engine'))

    def test_ai_release_scope_and_cold_readers_use_real_producer_paths(self):
        self.assertTrue(any('ai' in t['groups'] for t in qualify_m100.qualification_tests(json.loads((ROOT/'tools/validation/suites.json').read_text()))))
        manifest=json.loads((ROOT/'tools/validation/suites.json').read_text())
        tests=[entry for entry in manifest['tests'] if 'ai' in entry['groups']]
        gates=ROOT/'unused-qualification-fixture'
        commands=dict(qualify_m100.ai_cold_commands(tests,ROOT/'unused-build',gates))
        for name in qualify_m100.COLD_APPLICATIONS:
            entry=next(entry for entry in tests if entry['name']==name)
            expected=[argument.format(output=gates,root=ROOT) for argument in entry['args']]
            self.assertEqual(commands[name+'-cold'][1:],expected+['cold'])
        self.assertEqual(commands['ai-reservation-write'][1:],['write',gates/'ai-reservation-cold'])
        self.assertEqual(commands['ai-reservation-read'][1:],['read',gates/'ai-reservation-cold'])
        self.assertEqual(qualify_m100.ai_cold_commands([],ROOT/'unused-build',gates),[])
        spec=package_sdk.inventory(ROOT/'packaging/sdk-inventory.json')
        for name in ('ai_workshop','willow_town'):
            self.assertIn(name,package_source.LEARNING_PROJECTS)
            self.assertIn('projects/'+name,spec['directories'])

    def test_2d_release_scope_has_its_own_checks_and_source_fixtures(self):
        self.assertTrue(any('2d' in t['groups'] for t in qualify_m100.qualification_tests(json.loads((ROOT/'tools/validation/suites.json').read_text()))))
        spec=package_sdk.inventory(ROOT/'packaging/sdk-inventory.json')
        for name in package_source.LEARNING_PROJECTS:
            self.assertIn('projects/'+name,spec['directories']+spec.get('source_only_projects',[]))
            self.assertTrue(package_source.selected('projects/'+name+'/Scenes/main.judas','engine'))
        self.assertFalse(package_source.selected('projects/lunar_island/private.js','engine'))
        self.assertFalse(package_source.selected('projects/beacon_grove/Saves/private.judasstate','engine'))

    def test_qualification_imports_do_not_defeat_strict_source_packaging(self):
        with tempfile.TemporaryDirectory() as temporary:
            temporary=Path(temporary);source=temporary/'source';source.mkdir()
            for name in ('scripts/qualify_m100.py','scripts/prealpha_validate.py','tools/package_sdk.py','engine-version.json'):
                target=source/name;target.parent.mkdir(parents=True,exist_ok=True)
                shutil.copyfile(ROOT/name,target)
            def git(*args):
                subprocess.run(['git','-C',str(source),*args],check=True,capture_output=True)
            git('init');git('add','.')
            git('-c','user.name=Qualification','-c','user.email=fixture@example.invalid','-c','commit.gpgsign=false','commit','-m','fixture')
            environment=dict(os.environ)
            environment.pop('PYTHONDONTWRITEBYTECODE',None)
            environment.pop('PYTHONPYCACHEPREFIX',None)
            command=[sys.executable,'-c',"import sys;sys.path.insert(0,'scripts');import qualify_m100"]
            subprocess.run(command,cwd=source,env=environment,check=True)
            args=argparse.Namespace(source=source,output=temporary/'source.tar.gz',replace=False,
                profile='engine',channel='Alpha',allow_untracked=False)
            with self.assertRaisesRegex(ValueError,'__pycache__'):
                package_source.archive(args)
            self.assertFalse(args.output.exists())
            for cache in source.rglob('__pycache__'):shutil.rmtree(cache)
            subprocess.run(command,cwd=source,env=dict(environment,PYTHONDONTWRITEBYTECODE='1'),check=True)
            self.assertFalse(list(source.rglob('__pycache__')))
            package_source.archive(args)
            with tarfile.open(args.output) as archive:
                self.assertFalse(any('__pycache__' in m.name for m in archive))
            # Local developer bytecode is ignored too; authored unknown inputs
            # must still fail rather than being silently excluded.
            shutil.copyfile(ROOT/'.gitignore',source/'.gitignore');git('add','.gitignore')
            git('-c','user.name=Qualification','-c','user.email=fixture@example.invalid','-c','commit.gpgsign=false','commit','-m','ignore generated bytecode')
            subprocess.run(command,cwd=source,env=environment,check=True)
            self.assertTrue(list(source.rglob('__pycache__')))
            args.output=temporary/'with-cache.tar.gz';package_source.archive(args)
            (source/'authored-input.txt').write_text('intended content, not a generated cache')
            args.output=temporary/'unknown-input.tar.gz'
            with self.assertRaisesRegex(ValueError,'authored-input.txt'):
                package_source.archive(args)

    def test_relative_build_path_survives_isolated_regression_directory(self):
        # The extra native checks deliberately run outside the source checkout.
        # A relative executable must be resolved before changing child cwd.
        with tempfile.TemporaryDirectory(dir=ROOT) as temporary:
            temporary=Path(temporary)
            build=temporary/'build'
            relative=Path(os.path.relpath(build,Path.cwd()))
            output=temporary/'qualification'
            with patch.object(sys,'argv',['qualify_m100.py','--build',str(relative),'--output',str(output)]), \
                 patch.object(qualify_m100,'qualification_tests',return_value=[]), \
                 patch.object(qualify_m100,'EXTRA',['judas_joint_tests']), \
                 patch.object(qualify_m100.subprocess,'check_output',return_value='{"channel":"Alpha"}'), \
                 patch.object(qualify_m100.subprocess,'run',return_value=argparse.Namespace(returncode=0)) as launch:
                qualify_m100.main()
            executable='judas_joint_tests.exe' if os.name=='nt' else 'judas_joint_tests'
            checks=[c for c in launch.call_args_list if Path(c.args[0][0]).name==executable]
            self.assertEqual(len(checks),1)
            self.assertEqual(Path(checks[0].args[0][0]),build.resolve()/executable)
            self.assertEqual(checks[0].kwargs['cwd'],output.resolve())



class Packaging(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory();self.addCleanup(self.tmp.cleanup);self.root=Path(self.tmp.name)
        sdk(self.root/'linux','Linux')
        source=self.root/'source.tar.gz'
        payload=b'fixture source file'
        inventory=json.dumps({'schema':1,'files':[{'path':'engine-version.json','sha256':hashlib.sha256(payload).hexdigest()}]}).encode()
        info=json.dumps({'source_dirty':False,'channel':'Alpha','revision':'a'*40,'tree':'b'*40,'source_fingerprint':'c'*64,'source_files_sha256':hashlib.sha256(inventory).hexdigest()}).encode()
        with tarfile.open(source,'w:gz') as tar:
            for name,data in [('engine-version.json',payload),('JUDAS_SOURCE_FILES.json',inventory),('JUDAS_SOURCE_INFO.json',info)]:
                entry=tarfile.TarInfo(name);entry.size=len(data);tar.addfile(entry,io.BytesIO(data))
        source.with_name(source.name+'.build.json').write_text(json.dumps({'source':{'revision':'a'*40},'sha256':prepare_release.sha(source)}))
        notes=self.root/'notes.md';notes.write_text('Fixture release only, not published.')
        qualification=self.root/'qualification.json';qualification.write_text(json.dumps({'source_revision':'a'*40,'passed':True,'scope':'synthetic packaging fixture, not an engine qualification'}))
        self.args=argparse.Namespace(qualification=qualification,linux_sdk=self.root/'linux',source_archive=source,
            notes=notes,output=self.root/'candidate',channel='Alpha',epoch=1700000000)

    def test_manifest_summary_keeps_complete_release_asset(self):
        notes = ('# Example\n\n<!-- judas-update-summary:start -->\n'
                 'Back up your projects\nbefore updating.\n<!-- judas-update-summary:end -->\n'
                 '## Details\n' + 'Extended release notes.\n' * 500)
        self.args.notes.write_text(notes, encoding='utf-8')
        manifest = prepare_release.prepare(self.args)
        self.assertEqual(manifest['notes'], 'Back up your projects before updating.')
        self.assertEqual((self.args.output / 'RELEASE_NOTES.md').read_text(encoding='utf-8'), notes)
        self.assertEqual(publish_release.validate_candidate(self.args.output, 'a' * 40), manifest)

    def test_reproducible_candidate_and_default_dry_run(self):
        first=prepare_release.prepare(self.args)
        self.assertEqual(publish_release.validate_candidate(self.args.output,'a'*40),first)
        original={p.name:p.read_bytes() for p in self.args.output.iterdir()}
        self.args.output=self.root/'repeat';prepare_release.prepare(self.args)
        self.assertEqual(original,{p.name:p.read_bytes() for p in self.args.output.iterdir()})
        with patch.object(publish_release,'gh',side_effect=AssertionError('No GitHub calls in dry-run')):
            with patch.object(sys,'argv',['publish_release.py',str(self.args.output),'--accepted-commit','a'*40]):publish_release.main()

    def test_wrong_commit_and_corruption_never_publish(self):
        prepare_release.prepare(self.args)
        with self.assertRaises(ValueError):publish_release.validate_candidate(self.args.output,'b'*40)
        archive=next(self.args.output.glob('*Linux*.tar.gz'));archive.write_bytes(b'corrupt')
        with self.assertRaises(ValueError):publish_release.validate_candidate(self.args.output,'a'*40)

    def test_windows_sdk_cannot_be_prepared_as_linux(self):
        sdk(self.root/'windows', 'Windows')
        self.args.linux_sdk = self.root/'windows'
        with self.assertRaisesRegex(ValueError, 'Expected a Linux x86-64 SDK'):
            prepare_release.prepare(self.args)
        self.assertFalse(self.args.output.exists())

    def test_opengl_only_sdk_cannot_be_prepared_as_alpha_v2(self):
        sdk(self.root/'opengl-only','Linux',vulkan=False)
        self.args.linux_sdk=self.root/'opengl-only'
        with self.assertRaisesRegex(ValueError,'requires a dual-backend Linux SDK'):
            prepare_release.prepare(self.args)
        self.assertFalse(self.args.output.exists())

    def test_windows_manifest_and_extra_package_are_rejected(self):
        manifest = prepare_release.prepare(self.args)
        self.assertEqual({row['platform'] for row in manifest['artifacts']}, {'Linux', 'Source'})
        windows = dict(manifest['artifacts'][0], platform='Windows', name='windows-sdk.zip')
        windows['url'] = windows['url'].rsplit('/', 1)[0] + '/' + windows['name']
        legacy = dict(manifest, artifacts=manifest['artifacts'] + [windows])
        with self.assertRaisesRegex(ValueError, 'exactly a Linux'):
            publish_release.release_assets(legacy)
        extra = self.args.output/'windows-sdk.zip'
        extra.write_bytes(b'old package')
        with (self.args.output/'SHA256SUMS').open('a') as checksums:
            checksums.write(f'{prepare_release.sha(extra)}  {extra.name}\n')
        with self.assertRaisesRegex(ValueError, 'Unexpected or missing official release asset'):
            publish_release.validate_candidate(self.args.output, 'a'*40)

    def test_invalid_source_archive_is_rejected(self):
        self.args.source_archive.write_bytes(b'not an archive')
        self.args.source_archive.with_name(self.args.source_archive.name+'.build.json').write_text(json.dumps({'source':{'revision':'a'*40},'sha256':prepare_release.sha(self.args.source_archive)}))
        with self.assertRaises(tarfile.TarError):prepare_release.prepare(self.args)

    def test_unapproved_cli_cannot_reach_github(self):
        prepare_release.prepare(self.args)
        with patch.object(publish_release,'gh',side_effect=AssertionError('Unapproved publication must not contact GitHub')):
            with patch.object(sys,'argv',['publish_release.py',str(self.args.output),'--accepted-commit','a'*40,'--publish']):
                with self.assertRaises(SystemExit):publish_release.main()

    def test_remote_main_and_required_reviewers(self):
        manifest=prepare_release.prepare(self.args)
        with patch.object(publish_release,'gh',return_value=json.dumps({'commit':{'sha':'b'*40}})):
            with self.assertRaises(ValueError):publish_release.check_remote(manifest)
        with patch.object(publish_release,'gh',side_effect=[json.dumps({'commit':{'sha':'a'*40}}),json.dumps({'protection_rules':[]})]):
            with self.assertRaises(ValueError):publish_release.check_remote(manifest)

if __name__=='__main__':unittest.main()
