"""Synthetic host orchestration regressions; no native UI claim."""
from dataclasses import replace
from pathlib import Path
import tempfile
import unittest
from mapping_upgrade_host import MappingUpgradeHost
from mapping_upgrade_oracle import CUSTOM, EvidenceError, STAGES, decode, encode
from test_mapping_upgrade_oracle import BASE, OLD, NEW


class FakePackage:
    def __init__(self):
        self.rows = BASE
        self.events = []
        self.fault = None
        self.stage = 0

    def start_and_check(self, exe, folders, databases, expected_dll, *, inspect):
        self.events.append(('verified-start', expected_dll))
        self.stage += 1
        if self.fault == ('reset', self.stage): self.rows = BASE
        if self.fault == ('drop', self.stage): self.rows = self.rows[:-1]
        if self.fault == ('reorder', self.stage): self.rows = self.rows[::-1]
        if self.fault == ('script', self.stage): self.rows = self.rows[:-1] + (replace(self.rows[-1],script='wrong'),)
        if self.fault == ('missing-callback', self.stage): return 'original-profile'
        inspect(object())
        if self.fault == ('double-callback', self.stage): inspect(object())
        if self.fault == ('shutdown', self.stage): raise RuntimeError('shutdown failed')
        self.events.append(('verified-exit', expected_dll))
        return 'original-profile'


class FakeDialog:
    def __init__(self, package, root, exe, proc): self.p, self.root = package, root
    def export_fresh(self, name):
        self.p.events.append(('export', name))
        path = self.root / name
        with path.open('xb') as f: f.write(encode(self.p.rows))
        return path.read_bytes()
    def append_and_apply(self, path):
        self.p.events.append(('append', path.name))
        if self.p.fault != ('append-noop', 1): self.p.rows += decode(path.read_bytes())


class HostTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.p = FakePackage()
        self.host = MappingUpgradeHost(self.p,self.root,OLD,NEW,dialog_factory=FakeDialog)
    def stage(self, i):
        return self.host(None, (), (), (OLD,OLD,NEW,NEW)[i])
    def test_exact_four_starts_and_one_append(self):
        for i in range(4): self.assertEqual(self.stage(i),'original-profile')
        self.assertTrue(self.host.complete())
        self.assertEqual(self.p.rows,BASE+CUSTOM)
        self.assertEqual([x for x in self.p.events if x[0]=='append'],[('append','append-input.tm')])
        self.assertEqual([x[1] for x in self.p.events if x[0]=='export'],['baseline.tm']+[s+'.tm' for s in STAGES])
        self.assertEqual([x[1] for x in self.p.events if x[0]=='verified-exit'],[OLD,OLD,NEW,NEW])
    def test_append_noop(self):
        self.p.fault=('append-noop',1)
        with self.assertRaises(EvidenceError): self.stage(0)
        with self.assertRaises(EvidenceError): self.host.complete()
    def test_loss_mutations_at_each_restart(self):
        for stage in range(2,5):
            for fault in ('reset','drop','reorder','script'):
                with self.subTest(stage=stage,fault=fault), tempfile.TemporaryDirectory() as d:
                    p=FakePackage(); p.fault=(fault,stage)
                    host=MappingUpgradeHost(p,Path(d),OLD,NEW,dialog_factory=FakeDialog)
                    for i in range(stage-1): host(None,(),(),(OLD,OLD,NEW,NEW)[i])
                    with self.assertRaises(EvidenceError): host(None,(),(),(OLD,OLD,NEW,NEW)[stage-1])
                    with self.assertRaises(EvidenceError): host.complete()
    def test_wrong_version_rejected(self):
        with self.assertRaises(EvidenceError): self.host(None,(),(),NEW)
        self.assertEqual(self.host.count,0)
    def test_stale_fixture_and_export_are_not_reused(self):
        (self.root/'append-input.tm').write_bytes(b'stale')
        with self.assertRaises(FileExistsError): self.stage(0)
        with self.assertRaises(EvidenceError): self.host.complete()
    def test_callback_cardinality(self):
        for fault in ('missing-callback','double-callback'):
            with self.subTest(fault=fault), tempfile.TemporaryDirectory() as d:
                p=FakePackage(); p.fault=(fault,1)
                host=MappingUpgradeHost(p,Path(d),OLD,NEW,dialog_factory=FakeDialog)
                with self.assertRaises(EvidenceError): host(None,(),(),OLD)
                with self.assertRaises(EvidenceError): host.complete()
                with self.assertRaises(EvidenceError): host(None,(),(),OLD)
    def test_shutdown_failure_prevents_completion(self):
        self.p.fault=('shutdown',4)
        for i in range(3): self.stage(i)
        with self.assertRaisesRegex(RuntimeError,'shutdown failed'): self.stage(3)
        with self.assertRaises(EvidenceError): self.host.complete()
        with self.assertRaises(EvidenceError): self.stage(3)

if __name__ == '__main__': unittest.main(verbosity=2)
