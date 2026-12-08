#!/usr/bin/env python3
"""Exercise the actual SDK verifier against real disposable Git checkouts."""
from pathlib import Path
import runpy
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
VERIFY = runpy.run_path(str(ROOT / 'scripts/verify-version-transfer-sdk.py'))


class SDKTransferPins(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.checkout = Path(tmp.name)
        self.git('init', '-q')
        self.git('config', 'user.email', 'test@example.invalid')
        self.git('config', 'user.name', 'SDK fixture')
        self.git('config', 'core.autocrlf', 'false')
        self.pins = {}
        for path in VERIFY['SDK_FILES']:
            file = self.checkout / path
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes((path + '\n').encode())
            self.pins[path] = self.git('hash-object', path)
        self.git('add', '.')
        self.git('commit', '-qm', 'Fixture')
        self.commit = self.git('rev-parse', 'HEAD')
        self.tree = self.git('rev-parse', 'HEAD:vendor/sdk')
        self.path = next(iter(self.pins))

    def git(self, *args):
        return subprocess.run(['git', '-C', str(self.checkout), *args], check=True,
                              capture_output=True, text=True).stdout.strip()

    def verify(self, commit=None, tree=None, pins=None):
        VERIFY['verify_checkout'](self.checkout, commit or self.commit,
                                  tree or self.tree, pins or self.pins)

    def test_predecessor_inputs_exact(self):
        VERIFY['verify_predecessor_inputs'](self.checkout, self.pins)

    def test_predecessor_changed_commit(self):
        (self.checkout / self.path).write_bytes(b'changed preparation\n')
        self.git('add', '.')
        self.git('commit', '-qm', 'Incompatible dependency preparation')
        with self.assertRaisesRegex(ValueError, 'Dependency preparation changed'):
            VERIFY['verify_predecessor_inputs'](self.checkout, self.pins)

    def test_predecessor_missing_commit_path(self):
        with self.assertRaises(subprocess.CalledProcessError):
            VERIFY['verify_predecessor_inputs'](self.checkout, {'missing': '0' * 40})

    def test_exact_checkout(self):
        self.verify()

    def test_wrong_commit(self):
        with self.assertRaisesRegex(ValueError, 'commit/tree mismatch'):
            self.verify(commit='0' * 40)

    def test_wrong_tree(self):
        with self.assertRaisesRegex(ValueError, 'commit/tree mismatch'):
            self.verify(tree='0' * 40)

    def test_wrong_blob(self):
        with self.assertRaisesRegex(ValueError, 'source blob changed'):
            self.verify(pins={**self.pins, self.path: '0' * 40})

    def test_modified_worktree(self):
        (self.checkout / self.path).write_bytes(b'changed\n')
        with self.assertRaisesRegex(ValueError, 'working copy changed'):
            self.verify()

    def test_missing_worktree_file(self):
        (self.checkout / self.path).unlink()
        with self.assertRaisesRegex(ValueError, 'Missing or unsafe'):
            self.verify()

    def test_normal_crlf_checkout(self):
        self.git('config', 'core.autocrlf', 'true')
        for path in self.pins:
            file = self.checkout / path
            file.write_bytes(file.read_bytes().replace(b'\n', b'\r\n'))
        self.verify()

    def test_symlink_rejected(self):
        file = self.checkout / self.path
        target = self.checkout / 'outside.h'
        target.write_bytes(file.read_bytes())
        file.unlink()
        try:
            file.symlink_to(target)
        except OSError:
            self.skipTest('Symlink creation unavailable')
        with self.assertRaisesRegex(ValueError, 'Missing or unsafe'):
            self.verify()


if __name__ == '__main__':
    unittest.main(verbosity=2)
