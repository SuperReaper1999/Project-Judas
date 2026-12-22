"""Installed Linux desktop Node selection for both Play and Export."""
from pathlib import Path
import subprocess
import tempfile
import unittest


HELPER = Path(__file__).resolve().parents[1] / 'scripts/authoring_node.sh'


class AuthoringNode(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory(prefix='node test ')
        self.addCleanup(directory.cleanup)
        self.home = Path(directory.name)
        self.nvm = self.home / '.nvm'
        self.env = dict(HOME=str(self.home), PATH='.:relative::')

    def node(self, directory):
        directory.mkdir(parents=True, exist_ok=True)
        path = directory / 'node'
        path.write_text('#!/bin/sh\nprintf "%s\\n" "$0" "$@"\n')
        path.chmod(0o755)
        return path

    def launch(self, **env):
        return subprocess.run(['/bin/sh', HELPER, 'one two', '$(false)'], cwd=self.home,
                              env={**self.env, **env}, capture_output=True, text=True, timeout=5)

    def selects(self, path, **env):
        result = self.launch(**env)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.splitlines(), [str(path), 'one two', '$(false)'])

    def test_numeric_default_and_patch_order(self):
        for v in ('20.9.0', '20.10.0', '21.0.0'):
            self.node(self.nvm / 'versions/node' / ('v'+v) / 'bin')
        (self.nvm / 'alias').mkdir()
        (self.nvm / 'alias/default').write_text('20\n')
        self.selects(self.nvm / 'versions/node/v20.10.0/bin/node')

    def test_single_and_precedence(self):
        nvm = self.node(self.nvm / 'versions/node/v20.20.2/bin')
        system = self.node(self.home / 'preferred bin')
        self.selects(nvm)
        self.selects(system, PATH=str(system.parent))
        self.selects(nvm, PATH=str(system.parent), JUDAS_NODE=str(nvm))
        self.selects(system, NVM_BIN=str(system.parent))
        self.selects(nvm, HOME='/nonexistent', NVM_DIR=str(self.nvm))

    def test_missing_and_relative_paths(self):
        self.node(self.home)
        self.node(self.home / 'relative')
        result = self.launch()
        self.assertEqual(result.returncode, 127)
        self.assertIn('Node.js not found', result.stderr)
        self.assertIn('JUDAS_NODE', result.stderr)
        self.assertIn('absolute path', self.launch(JUDAS_NODE='./node').stderr)

    def test_ambiguous_install_never_executes_alias(self):
        for version in ('v20.0.0','v21.0.0'):
            self.node(self.nvm / 'versions/node' / version / 'bin')
        (self.nvm / 'alias').mkdir()
        (self.nvm / 'alias/default').write_text('$(touch unexpected)\n')
        result = self.launch()
        self.assertEqual(result.returncode, 127)
        self.assertIn('Multiple Node.js', result.stderr)
        self.assertFalse((self.home/'unexpected').exists())
