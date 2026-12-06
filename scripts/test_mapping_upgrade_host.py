"""Actual persisted mapping sequence with synthetic host boundary and real SQLite."""
from dataclasses import replace
from pathlib import Path
import tempfile
import unittest
from mapping_upgrade_profile import PersistedMappingHost, decode_profile_blob, read_profile_snapshot, stored, CANCELLED
from mapping_upgrade_oracle import CUSTOM, Row, STAGES, encode, decode
from test_mapping_upgrade_oracle import BASE, OLD, NEW
from test_mapping_upgrade_profile import blob, create_store


class FakePackage:
    def __init__(self,host):
        self.host=host;self.rows=BASE;self.events=[];self.stage=0;self.live=False;self.fault=None
        self.db=host/'profile'/'config.sqlite'
    def no_host(self):
        if self.live:raise RuntimeError('host still running')
    def start_and_check(self,exe,folders,databases,expected_dll,*,inspect):
        self.no_host();self.stage+=1;self.live=True
        self.events.append(('verified-start',expected_dll))
        try:
            if self.fault==('missing-callback',self.stage):pass
            else:
                inspect(object())
                if self.fault==('double-callback',self.stage):inspect(object())
            if self.fault==('shutdown',self.stage):raise RuntimeError('shutdown failed')
            if self.stage==5 and hasattr(self,'late_rows'):self.rows=self.late_rows
            if self.fault==('reset',self.stage):self.rows=BASE
            if self.fault==('drop',self.stage):self.rows=self.rows[:-1]
            if self.fault==('reorder',self.stage):self.rows=self.rows[::-1]
            if self.fault==('script',self.stage):self.rows=self.rows[:-1]+(replace(self.rows[-1],script='wrong'),)
            if self.fault==('flag',self.stage):self.rows=self.rows[:-1]+(replace(self.rows[-1],flags=('0',*self.rows[-1].flags[1:])),)
            if self.fault==('tamper-export',self.stage):
                # Mutate only this stage's actual exported receipt.
                name='baseline.tm' if self.stage==1 else STAGES[self.stage-2]+'.tm'
                (self.host.parent/'mapping-evidence'/name).write_bytes(b'tampered')
            if self.fault==('relocate',self.stage):
                self.db.unlink();self.db=self.host/'config.sqlite'
            create_store(self.db,blob(self.rows))
        finally:self.live=False
        self.events.append(('verified-exit',expected_dll))
        return self.host/'discogger-profile.db'
    def snapshot(self,host):
        self.no_host();self.events.append(('read-only-profile',self.stage))
        return read_profile_snapshot(host)


class FakeDialog:
    def __init__(self,package,root,exe,proc):self.p,self.root=package,root
    def export_legacy_probe(self,name):
        self.p.events.append(('legacy-export-probe',name))
        raw=encode(self.p.rows) if self.p.fault==('old-export-valid',self.p.stage) else b''
        if self.p.fault==('old-export-corrupt',self.p.stage):raw=b'bad'
        with (self.root/name).open('xb') as f:f.write(raw)
        return raw
    def export_fresh(self,name):
        self.p.events.append(('mod-export',name))
        rows=self.p.rows
        if self.p.fault==('bad-mod-export',self.p.stage):rows=rows[:-1]
        if self.p.fault==('multivalue',self.p.stage):rows=rows[:-1]+(replace(rows[-1],flags=(*rows[-1].flags[:5],'1')),)
        if self.p.fault==('derived-change',self.p.stage):rows=(replace(rows[0],flags=(*rows[0].flags[:5],'1')),)+rows[1:]
        raw=b'' if self.p.fault==('empty-mod-export',self.p.stage) else encode(rows)
        with (self.root/name).open('xb') as f:f.write(raw)
        return raw
    def append_and_apply(self,path):
        self.p.events.append(('legacy-append',path.name))
        rows=decode_profile_blob(len(CUSTOM).to_bytes(4,'little')+path.read_bytes())
        if self.p.fault!=('append-noop',self.p.stage):self.p.rows+=tuple(Row(r.guid,r.name,r.script,(*r.flags,'0')) for r in rows)
        if self.p.fault==('fixture-changed',self.p.stage):path.write_bytes(b'tampered')
    def append_and_cancel(self,path,name,*,changed):
        self.p.events.append(('append-cancel',path.name,changed))
        rows=self.p.rows
        supplied=decode(path.read_bytes())
        additions=tuple(r for r in supplied if r.guid not in {x.guid for x in rows})
        pending=rows+additions
        if self.p.fault==('duplicate-insert',self.p.stage) and not changed:
            # Wrong duplicate receipt, but valid unique GUID so the comparison catches it.
            pending=rows+(replace(CANCELLED[0],guid='11111111-2222-3333-4444-555555555555'),)
        if self.p.fault==('cancel-noop',self.p.stage) and changed:pending=rows
        if self.p.fault==('cancel-persist',self.p.stage) and changed:self.p.rows=pending
        if self.p.fault==('cancel-late-persist',self.p.stage) and changed:self.p.late_rows=pending
        data=encode(pending)
        with (self.root/name).open('xb') as f:f.write(data)
        return data


class HostTests(unittest.TestCase):
    def make(self,root):
        self.root=Path(root).resolve();host=self.root/'host';host.mkdir();self.exe=host/'foobar2000.exe';self.exe.touch()
        self.evidence=self.root/'mapping-evidence';self.evidence.mkdir()
        self.p=FakePackage(host)
        self.host=PersistedMappingHost(self.p,self.evidence,OLD,NEW,dialog_factory=FakeDialog,profile_reader=self.p.snapshot,legacy_json_supported=False)
    def setUp(self):
        temp=tempfile.TemporaryDirectory();self.addCleanup(temp.cleanup);self.make(temp.name)
    def stage(self,i):return self.host(self.exe,(),(),(OLD,OLD,NEW,NEW)[i])
    def complete(self):
        for i in range(4):self.stage(i)
        self.assertTrue(self.host.complete())
    def test_exact_five_starts_and_four_upgrade_stages(self):
        self.complete()
        self.assertEqual(self.p.rows,BASE+CUSTOM)
        self.assertEqual([x[1] for x in self.p.events if x[0]=='verified-start'],[OLD,OLD,OLD,NEW,NEW])
        self.assertEqual([x[1] for x in self.p.events if x[0]=='read-only-profile'],[1,1,2,2,3,3,4,4,5,5])
        self.assertEqual([x for x in self.p.events if x[0]=='legacy-append'],[('legacy-append','append-input.tm')])
        self.assertEqual([x[1] for x in self.p.events if x[0]=='legacy-export-probe'],['baseline.tm',STAGES[0]+'.tm',STAGES[1]+'.tm'])
        self.assertEqual([x[1] for x in self.p.events if x[0]=='mod-export'],[STAGES[2]+'.tm','duplicate-reopened.tm','cancel-reopened.tm',STAGES[3]+'.tm'])
        self.assertEqual(len(self.host.files.records),12)
    def test_valid_predecessor_json_is_also_checked(self):
        self.p.fault=('old-export-valid',1);self.complete()
    def test_supported_predecessor_must_export(self):
        self.host.legacy_json_supported=True
        with self.assertRaisesRegex(RuntimeError,'invalid evidence file size'):self.stage(0)
        with self.assertRaises(RuntimeError):self.host.complete()
    def test_export_tampered_across_shutdown(self):
        for stage in range(1,6):
            with self.subTest(stage=stage),tempfile.TemporaryDirectory() as d:
                self.make(d);self.p.fault=('tamper-export',stage);i=max(0,stage-2)
                for j in range(i):self.stage(j)
                with self.assertRaisesRegex(RuntimeError,'changed across shutdown'):self.stage(i)
                self.assertNotIn(('read-only-profile',stage),self.p.events)
    def test_nonempty_corrupt_predecessor_json_is_not_ignored(self):
        self.p.fault=('old-export-corrupt',1)
        with self.assertRaises(RuntimeError):self.stage(0)
        with self.assertRaises(RuntimeError):self.host.complete()
    def test_old_append_noop_detected(self):
        self.p.fault=('append-noop',2)
        with self.assertRaisesRegex(RuntimeError,'count changed'):self.stage(0)
        with self.assertRaises(RuntimeError):self.host.complete()
    def test_persisted_loss_each_stage(self):
        for physical_stage in range(2,6):
            for fault in ('reset','drop','reorder','script','flag'):
                with self.subTest(stage=physical_stage,fault=fault),tempfile.TemporaryDirectory() as d:
                    self.make(d);self.p.fault=(fault,physical_stage);i=physical_stage-2
                    for j in range(i):self.stage(j)
                    with self.assertRaises(RuntimeError):self.stage(i)
                    with self.assertRaises(RuntimeError):self.host.complete()
    def test_mod_gui_and_persisted_rows_both_required(self):
        for stage in (4,5):
            for fault in ('bad-mod-export','empty-mod-export','multivalue'):
                with self.subTest(stage=stage,fault=fault),tempfile.TemporaryDirectory() as d:
                    self.make(d);self.p.fault=(fault,stage)
                    for i in range(stage-2):self.stage(i)
                    with self.assertRaises(RuntimeError):self.stage(stage-2)
                    with self.assertRaises(RuntimeError):self.host.complete()
    def test_derived_flag_change_between_mod_exports_rejected(self):
        self.p.fault=('derived-change',5)
        for i in range(3):self.stage(i)
        with self.assertRaisesRegex(RuntimeError,'changed on restart'):self.stage(3)
    def test_callback_and_shutdown_fail_before_profile_read(self):
        for stage in (1,2,3,4,5):
            for fault in ('missing-callback','double-callback','shutdown'):
                with self.subTest(stage=stage,fault=fault),tempfile.TemporaryDirectory() as d:
                    self.make(d);self.p.fault=(fault,stage)
                    i=max(0,stage-2)
                    for j in range(i):self.stage(j)
                    with self.assertRaises(RuntimeError):self.stage(i)
                    self.assertNotIn(('read-only-profile',stage),self.p.events)
                    with self.assertRaises(RuntimeError):self.host.complete()
                    with self.assertRaises(RuntimeError):self.stage(i)
    def test_wrong_version_rejected(self):
        with self.assertRaises(RuntimeError):self.host(self.exe,(),(),NEW)
        self.assertEqual(self.p.events,[])
    def test_profile_relocation_rejected(self):
        self.p.fault=('relocate',3);self.stage(0)
        with self.assertRaisesRegex(RuntimeError,'relocated'):self.stage(1)
    def test_stale_fixture_or_tampered_fixture(self):
        (self.evidence/'append-input.tm').write_bytes(b'stale')
        with self.assertRaisesRegex(RuntimeError,'stale mapping evidence'):self.stage(0)
        with tempfile.TemporaryDirectory() as d:
            self.make(d);self.p.fault=('fixture-changed',2)
            with self.assertRaisesRegex(RuntimeError,'evidence changed across shutdown'):self.stage(0)
    def test_incomplete_sequence_never_passes(self):
        for i in range(3):
            self.stage(i)
            with self.assertRaises(RuntimeError):self.host.complete()

    def test_duplicate_and_cancel_failures(self):
        for fault,expected in (('duplicate-insert','duplicate: pending'),('cancel-noop','cancel: pending'),('cancel-persist','cancel: reopened')):
            with self.subTest(fault=fault),tempfile.TemporaryDirectory() as d:
                self.make(d);self.p.fault=(fault,4)
                for j in range(2):self.stage(j)
                with self.assertRaisesRegex(RuntimeError,expected):self.stage(2)
                with self.assertRaises(RuntimeError):self.host.complete()
    def test_late_cancel_persistence(self):
        self.p.fault=('cancel-late-persist',4)
        for j in range(3):self.stage(j)
        with self.assertRaisesRegex(RuntimeError,'persisted mapping count changed'):self.stage(3)
        with self.assertRaises(RuntimeError):self.host.complete()
    def test_previous_empty_export_changed_before_restart(self):
        self.stage(0);(self.evidence/'baseline.tm').write_bytes(b'changed')
        with self.assertRaisesRegex(RuntimeError,'recorded mapping evidence changed'):self.stage(1)
        self.assertEqual(self.p.stage,2)
    def test_profile_modified_between_clean_starts(self):
        self.stage(0);create_store(self.p.db,blob(BASE))
        with self.assertRaisesRegex(RuntimeError,'profile changed between clean starts'):self.stage(1)
        self.assertEqual(self.p.stage,2)
    def test_final_profile_modified(self):
        self.complete();create_store(self.p.db,blob(BASE))
        with self.assertRaisesRegex(RuntimeError,'final SDK mapping profile changed'):self.host.complete()
        with self.assertRaises(RuntimeError):self.host.complete()
    def test_final_probe_deleted(self):
        self.complete();(self.evidence/'cancel-pending.tm').unlink()
        with self.assertRaises(RuntimeError):self.host.complete()
        with self.assertRaises(RuntimeError):self.host.complete()
    def test_all_twelve_receipts_and_explicit_empty_policy(self):
        self.complete()
        self.assertEqual(set(self.host.files.records),{'baseline.tm','append-input.tm','predecessor_applied.tm','predecessor_restart.tm','mod_first_start.tm','mod_restart.tm','duplicate-input.tm','cancel-input.tm','duplicate-pending.tm','duplicate-reopened.tm','cancel-pending.tm','cancel-reopened.tm'})
        self.assertEqual({name for name,entry in self.host.files.records.items() if entry[2]}, {'baseline.tm','predecessor_applied.tm','predecessor_restart.tm'})
        self.assertEqual(decode((self.evidence/'duplicate-input.tm').read_bytes()),CUSTOM)
        self.assertEqual(decode((self.evidence/'cancel-input.tm').read_bytes()),CANCELLED)
        self.assertEqual(self.p.rows,BASE+CUSTOM)

if __name__=='__main__':unittest.main()
