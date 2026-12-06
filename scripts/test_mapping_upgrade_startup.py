"""Exercise the original package startup boundary with the cumulative mapping harness.
All Windows calls are simulated; no claim of native GUI qualification.
"""
from contextlib import redirect_stdout
import importlib.util
import io
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import host_startup_guard
from mapping_upgrade_host import MappingUpgradeHost
from mapping_upgrade_oracle import CUSTOM, EvidenceError, STAGES
from test_mapping_upgrade_host import FakeDialog
from test_mapping_upgrade_oracle import BASE, OLD, NEW
from test_mapping_upgrade_profile import blob, create_store
from mapping_upgrade_profile import read_profile_snapshot


def load_package():
    spec = importlib.util.spec_from_file_location('mapping_startup_package', Path(__file__).with_name('host-discogger-package.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class StartupMigrationTests(unittest.TestCase):
    def run_cycle(self, target=None, phase=None, transient=False):
        with tempfile.TemporaryDirectory() as temp, redirect_stdout(io.StringIO()) as log:
            root = Path(temp).resolve()
            host_dir=root/'host';host_dir.mkdir()
            package = load_package()
            package.rows, package.events, package.fault, package.stage = BASE, [], None, 0
            clock = [0.0]
            processes, exits, kills, closes = [], [], [], []
            inventory_calls = [0]
            popup_start = [None]
            profile = host_dir / 'profile.db'
            hashes = (OLD, OLD, NEW, NEW)

            class Process:
                pid = 123
                code = None
                def poll(self): return self.code
                def kill(self):
                    kills.append(package.stage)
                    self.code = -1
                def wait(self, timeout): return self.code

            def spawn(args, cwd):
                package.stage += 1
                inventory_calls[0] = 0
                popup_start[0] = None
                proc = Process()
                processes.append(proc)
                return proc

            def inventory(command):
                inventory_calls[0] += 1
                return ['synthetic verified module']

            def observe_windows(pid):
                self.assertEqual(pid, 123)
                visible = [(10, 'foobar2000 v2.26.1')]
                active = package.stage == target and inventory_calls[0] == phase
                if active:
                    if popup_start[0] is None: popup_start[0] = clock[0]
                    if not transient or clock[0] - popup_start[0] < 1:
                        visible.append((11, 'Information'))
                return visible

            def shutdown(args, **kwargs):
                self.assertEqual(args[-1], '/exit')
                create_store(host_dir/'profile'/'config.sqlite',blob(package.rows))
                exits.append(package.stage)
                processes[-1].code = 0

            def describe(pid, hwnd, title):
                return repr(title)

            # Original start_and_check and wait_for_startup execute, with
            # OS, clock, profile and already-tested DLL-readback edges mocked.
            real_wait = package.wait_for_ready
            def wait(*args, **kwargs):
                return real_wait(*args, **kwargs, describe=describe)
            with patch.dict(package.__dict__, dict(
                no_host=lambda: None, observed_database=lambda _: profile,
                subprocess=SimpleNamespace(Popen=spawn, run=shutdown),
                ps=inventory, verified_loaded_module=lambda *_: 0,
                windows=observe_windows, close_window=closes.append,
                responsive=lambda _: True, wait_for_ready=wait,
                describe_native_window=describe,
            )), patch.object(host_startup_guard.time, 'monotonic', lambda: clock[0]), \
                    patch.object(host_startup_guard.time, 'sleep', lambda seconds: clock.__setitem__(0, clock[0]+seconds)):
                host = MappingUpgradeHost(package, root, OLD, NEW, dialog_factory=FakeDialog, profile_reader=read_profile_snapshot, legacy_json_supported=False)
                if target is None or transient:
                    for digest in hashes:
                        self.assertEqual(host(host_dir/'foobar2000.exe', (), [profile], digest), profile)
                    self.assertTrue(host.complete())
                    self.assertEqual(package.rows, BASE+CUSTOM)
                    self.assertEqual(exits, [1,2,3,4,5])
                    self.assertEqual(kills, [])
                    self.assertEqual(len(host.files.records), 12)
                    if transient: self.assertIn('DISCOGGER_STARTUP_UNKNOWN_WINDOW', log.getvalue())
                else:
                    completed=max(0,target-2)
                    for digest in hashes[:completed]:
                        host(host_dir/'foobar2000.exe', (), [profile], digest)
                    with self.assertRaisesRegex(RuntimeError, 'unexpected native startup modal'):
                        host(host_dir/'foobar2000.exe', (), [profile], hashes[completed])
                    self.assertEqual(host.count, completed)
                    self.assertEqual(exits, list(range(1,target)))
                    self.assertEqual(kills, [target])
                    self.assertTrue(host.failed)
                    self.assertNotIn('DISCOGGER_MAPPING_UPGRADE_STAGE='+STAGES[completed]+' PASS', log.getvalue())
                    target_name='baseline.tm' if target==1 else STAGES[completed]+'.tm'
                    if phase in (0,1): self.assertNotIn(target_name, host.files.records)
                    else: self.assertIn(target_name, host.files.records)
                    with self.assertRaises(EvidenceError): host.complete()
                    with self.assertRaises(EvidenceError): host(host_dir/'foobar2000.exe', (), [profile], hashes[completed])
                self.assertEqual(closes, [], 'unknown Information window must not be closed')

    def test_complete_real_package_boundary(self):
        self.run_cycle()

    def test_unknown_modal_at_initial_start(self):
        for stage in range(1,6):
            with self.subTest(stage=stage): self.run_cycle(stage, 0)

    def test_unknown_modal_at_pre_and_post_inspection(self):
        for stage in range(1,6):
            for phase in (1,2):
                with self.subTest(stage=stage,phase=phase): self.run_cycle(stage, phase)

    def test_transient_popup_must_clear_before_progress(self):
        for phase in (0,1,2):
            with self.subTest(phase=phase): self.run_cycle(1, phase, transient=True)
