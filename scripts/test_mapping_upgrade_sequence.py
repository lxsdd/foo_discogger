"""Exercise the complete original upgrade and readiness sequence together.

Real synthetic SQLite, package members, mapping evidence files, hashes, and
replacement functions. Only the Windows process/window and GUI edges are
simulated. The required Win32/x64 real host gate remains separate.
"""
from contextlib import closing, redirect_stdout
import importlib.util
import io
from pathlib import Path
import sqlite3
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import host_startup_guard
from mapping_upgrade_host import MappingUpgradeHost
from mapping_upgrade_oracle import CUSTOM, STAGES, EvidenceError
from test_mapping_upgrade_host import FakeDialog
from test_mapping_upgrade_oracle import BASE
from test_mapping_upgrade_profile import blob, create_store
from mapping_upgrade_profile import read_profile_snapshot


def load_upgrade():
    spec = importlib.util.spec_from_file_location('sequence_upgrade', Path(__file__).with_name('host-discogger-upgrade.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def make_seed(path, title):
    with closing(sqlite3.connect(path)) as db:
        db.execute('CREATE TABLE def_credit(id INTEGER PRIMARY KEY,name TEXT,tagtype TEXT,"desc" TEXT,titleformat TEXT)')
        db.execute('INSERT INTO def_credit VALUES(1,?,NULL,NULL,"x")', (title,))
        db.execute('CREATE TABLE history_releases(id INTEGER PRIMARY KEY,release_id INT,title TEXT,date TEXT,cmd_id INT,cmd_text TEXT,artist_id INT,artist_name TEXT)')
        db.commit()
    return path.read_bytes()


class CombinedUpgradeTests(unittest.TestCase):
    def run_cycle(self, arch, db_index, fault=None, expected=None, expected_starts=5):
        with tempfile.TemporaryDirectory() as temp, redirect_stdout(io.StringIO()) as log:
            root = Path(temp).resolve()
            host_dir = root / 'host'; host_dir.mkdir()
            evidence = root / 'mapping-evidence'; evidence.mkdir()
            up = load_upgrade(); p = up.package_host
            folders, databases, mirrors = p.native_package_layout(host_dir, arch)
            for db in databases: db.parent.mkdir(parents=True, exist_ok=True)
            profile = databases[db_index]
            source = folders[0] if profile.parent.parent == folders[0].parent.parent else mirrors[0]
            old = {n: (make_seed(root/'old.db', 'old seed') if n == p.DB else b'old '+n.encode()) for n in p.MEMBERS}
            new = {n: (make_seed(root/'new.db', 'new seed') if n == p.DB else b'new '+n.encode()) for n in p.MEMBERS}
            self.assertNotEqual(old[p.DB], new[p.DB])
            old_hash, new_hash = p.digest(old[p.MEMBERS[0]]), p.digest(new[p.MEMBERS[0]])
            expected_hashes = (old_hash, old_hash, old_hash, new_hash, new_hash)
            p.rows, p.events, p.fault, p.stage = BASE, [], None, 0
            clock = [0.0]
            starts, exits, kills, closes, processes = [], [], [], [], []
            module_calls = [0]
            observations = []

            class Process:
                pid = 123
                code = None
                def poll(self): return self.code
                def kill(self):
                    kills.append(p.stage)
                    self.code = -1
                def wait(self, timeout): return self.code

            def guard():
                self.assertTrue(all(proc.poll() is not None for proc in processes), 'live process during replacement')

            def spawn(args, cwd):
                guard()
                p.stage += 1
                module_calls[0] = 0
                self.assertEqual(len(list(host_dir.rglob(p.MEMBERS[0]))), 1)
                self.assertEqual(p.digest((folders[0]/p.MEMBERS[0]).read_bytes()), expected_hashes[p.stage-1])
                p.verify_seed_mirrors(mirrors, old if p.stage <= 3 else new)
                if not profile.exists(): profile.write_bytes((source/p.DB).read_bytes())
                if p.stage == 4 and fault == 'reset-db': profile.write_bytes(new[p.DB])
                if p.stage == 5 and fault == 'late-history-loss':
                    with closing(sqlite3.connect(profile)) as db:
                        db.execute('DELETE FROM history_releases'); db.commit()
                if p.stage == 4 and fault == 'duplicate-db': databases[1-db_index].write_bytes(old[p.DB])
                if p.stage == 5 and hasattr(p, 'late_rows'): p.rows = p.late_rows
                if p.stage == 4 and fault == 'cancel-late': p.fault = ('cancel-late-persist', 4)
                if p.stage == 5 and fault == 'mapping-loss': p.rows = BASE
                starts.append(p.stage)
                proc = Process(); processes.append(proc)
                return proc

            def inventory(command):
                module_calls[0] += 1
                module = str(folders[0]/p.MEMBERS[0])
                if p.stage == 4 and fault == 'duplicate-module': return [module, module]
                if p.stage == 4 and fault == 'wrong-module-hash':
                    (folders[0]/p.MEMBERS[0]).write_bytes(old[p.MEMBERS[0]])
                return [module]

            def observe_windows(pid):
                self.assertEqual(pid, 123)
                visible = [(10, 'foobar2000 v2.26.1')]
                if p.stage == 4 and fault == 'late-modal' and module_calls[0] >= 2:
                    visible.append((11, 'Information'))
                return visible

            def shutdown(args, **kwargs):
                self.assertEqual(args[-1], '/exit')
                if p.stage == 3 and fault == 'seed-tampered': (mirrors[0]/p.DB).write_bytes(b'tampered')
                if p.stage == 5 and fault == 'evidence-tampered': (evidence/(STAGES[-1]+'.tm')).write_bytes(b'tampered')
                create_store(host_dir/'profile'/'config.sqlite',blob(p.rows))
                exits.append(p.stage)
                processes[-1].code = 1 if p.stage == 5 and fault == 'shutdown' else 0

            def describe(pid, hwnd, title):
                observations.append((pid, hwnd, title))
                return repr(title)

            real_wait = p.wait_for_ready
            def wait(*args, **kwargs): return real_wait(*args, **kwargs, describe=describe)
            with patch.dict(p.__dict__, dict(
                no_host=guard, subprocess=SimpleNamespace(Popen=spawn, run=shutdown),
                ps=inventory, windows=observe_windows, close_window=closes.append,
                responsive=lambda _: True, wait_for_ready=wait, describe_native_window=describe,
            )), patch.object(host_startup_guard.time, 'monotonic', lambda: clock[0]), \
                    patch.object(host_startup_guard.time, 'sleep', lambda seconds: clock.__setitem__(0, clock[0]+seconds)):
                mapping = MappingUpgradeHost(p, evidence, old_hash, new_hash, dialog_factory=FakeDialog, profile_reader=read_profile_snapshot, legacy_json_supported=False)
                def qualify():
                    up.exercise_upgrade(host_dir/'foobar2000.exe', folders, databases, old, new,
                                        start=mapping, guard=guard, seed_mirrors=mirrors)
                    self.assertTrue(mapping.complete())
                if fault is None:
                    qualify()
                    self.assertEqual(mapping.count, 4)
                    self.assertEqual(exits, [1,2,3,4,5]); self.assertEqual(kills, [])
                    self.assertEqual(p.rows, BASE+CUSTOM)
                    self.assertEqual(len(mapping.files.records), 12)
                    self.assertEqual(p.credit_rows(profile)[0][1], 'old seed')
                    self.assertEqual(len(up.history_rows(profile)), 4)
                    self.assertEqual(p.observed_database(databases), profile)
                    up.verify_members(folders[0], new); p.verify_seed_mirrors(mirrors, new)
                else:
                    with self.assertRaisesRegex(RuntimeError, expected): qualify()
                    # Even when mapping observation completed, an independent
                    # DB/package failure must block aggregate acceptance.
                    final_stage = 'DISCOGGER_MAPPING_UPGRADE_STAGE='+STAGES[-1]+' PASS'
                    if fault == 'late-history-loss':
                        # Mapping evidence is valid, but the independent DB
                        # gate failed. Never confuse a sub-gate with aggregate PASS.
                        self.assertTrue(mapping.complete())
                        self.assertIn(final_stage, log.getvalue())
                    else:
                        with self.assertRaises(EvidenceError): mapping.complete()
                        self.assertNotIn(final_stage, log.getvalue())
                    if fault == 'late-modal':
                        self.assertGreaterEqual(len(observations), 2)
                        self.assertIn('DISCOGGER_STARTUP_TERMINAL_WINDOW', log.getvalue())
                self.assertEqual(starts, list(range(1,expected_starts+1)))
                self.assertEqual(closes, [], 'unknown Information must not be dismissed')
                guard()

    def test_all_architecture_and_profile_root_combinations(self):
        for arch in ('Win32', 'x64'):
            for db in (0, 1):
                with self.subTest(arch=arch, db=db): self.run_cycle(arch, db)

    def test_profile_database_mutations(self):
        for arch in ('Win32', 'x64'):
            for fault, expected, count in (('reset-db', 'upgrade lost synthetic user state', 4),
                                           ('late-history-loss', 'mod restart lost synthetic user state', 5),
                                           ('duplicate-db', 'ambiguous portable profile database', 4)):
                with self.subTest(arch=arch, fault=fault): self.run_cycle(arch, 1, fault, expected, count)

    def test_module_and_seed_mutations(self):
        for arch in ('Win32', 'x64'):
            for fault, expected, count in (('seed-tampered', 'alternate seed readback mismatch', 3),
                                           ('duplicate-module', 'missing or duplicate loaded Discogger DLL', 4),
                                           ('wrong-module-hash', 'loaded package DLL hash mismatch', 4)):
                with self.subTest(arch=arch, fault=fault): self.run_cycle(arch, 1, fault, expected, count)

    def test_mapping_and_shutdown_mutations(self):
        for arch in ('Win32', 'x64'):
            for fault, expected, count in (('mapping-loss', 'persisted mapping count changed', 5),
                                           ('cancel-late', 'persisted mapping count changed', 5),
                                           ('evidence-tampered', 'native mapping evidence changed across shutdown', 5),
                                           ('shutdown', 'native host did not shut down cleanly', 5),
                                           ('late-modal', 'unexpected native startup modal', 4)):
                with self.subTest(arch=arch, fault=fault): self.run_cycle(arch, 1, fault, expected, count)
