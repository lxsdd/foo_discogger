"""Receipt integrity regressions for the five-start migration sequence."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from mapping_upgrade_oracle import EvidenceError
from mapping_upgrade_evidence import EvidenceFiles, read_snapshot
from mapping_upgrade_evidence_windows import FileId, FileBasic, FileStandard, native_stamp


class EvidenceTests(unittest.TestCase):
    def setUp(self):
        temp=tempfile.TemporaryDirectory();self.addCleanup(temp.cleanup)
        self.root=Path(temp.name).resolve();self.files=EvidenceFiles(self.root)
        self.path=self.root/'baseline.tm'
    def test_explicit_empty_probe_only(self):
        self.files.fresh('baseline.tm');self.path.touch()
        self.assertEqual(self.files.record('baseline.tm',b'',allow_empty=True),b'')
        self.files.check_all()
        second=self.files.fresh('mod_first_start.tm');second.touch()
        with self.assertRaisesRegex(EvidenceError,'size'):self.files.record(second.name,b'')
        with self.assertRaisesRegex(EvidenceError,'policy refused'):self.files.record(second.name,b'',allow_empty=True)
        with self.assertRaisesRegex(EvidenceError,'size'):self.files.create('empty-fixture.tm',b'')
    def test_empty_probe_cannot_disappear_or_change(self):
        self.path.touch();self.files.record(self.path.name,b'',allow_empty=True)
        self.path.write_bytes(b'changed')
        with self.assertRaisesRegex(EvidenceError,'changed'):self.files.check_all()
    def test_freshness_and_name_bound(self):
        for name in ('../escape.tm','C:/bad.tm','/bad.tm','UPPER.tm','a.tm/..','bad.json',''):
            with self.subTest(name=name),self.assertRaises(EvidenceError):self.files.fresh(name)
        self.path.write_bytes(b'stale')
        with self.assertRaisesRegex(EvidenceError,'stale'):self.files.fresh(self.path.name)
        self.files.record(self.path.name,b'stale')
        with self.assertRaises(EvidenceError):self.files.record(self.path.name,b'stale')
    def test_reported_receipt_must_match_file(self):
        self.path.write_bytes(b'actual')
        with self.assertRaisesRegex(EvidenceError,'differs'):self.files.record(self.path.name,b'invented')
        self.assertEqual(self.files.records,{})
    def test_replacement_same_bytes_refused(self):
        self.files.create(self.path.name,b'actual');other=self.root/'replacement'
        other.write_bytes(b'actual');os.replace(other,self.path)
        with self.assertRaisesRegex(EvidenceError,'changed'):self.files.check_all()
    def test_same_size_mutation_with_restored_mtime(self):
        self.files.create(self.path.name,b'original');info=self.path.stat()
        self.path.write_bytes(b'changed!');os.utime(self.path,ns=(info.st_atime_ns,info.st_mtime_ns))
        with self.assertRaisesRegex(EvidenceError,'changed'):self.files.check_all()
    def test_missing_after_record(self):
        self.files.create(self.path.name,b'actual');self.path.unlink()
        with self.assertRaises(EvidenceError):self.files.check_all()
    def test_hardlink_refused(self):
        self.files.create(self.path.name,b'actual')
        try:os.link(self.path,self.root/'second')
        except OSError:self.skipTest('hardlink unavailable')
        with self.assertRaisesRegex(EvidenceError,'unsafe'):self.files.check_all()
    def test_symlink_refused(self):
        other=self.root/'target';other.write_bytes(b'actual')
        try:self.path.symlink_to(other)
        except OSError:self.skipTest('symlink unavailable')
        with self.assertRaises(EvidenceError):self.files.record(self.path.name,b'actual')
    def test_directory_refused(self):
        self.path.mkdir()
        with self.assertRaises(EvidenceError):self.files.record(self.path.name,b'')
    def test_oversized_refused(self):
        self.path.write_bytes(b'1234')
        with patch('mapping_upgrade_evidence.MAX_BYTES',3),self.assertRaisesRegex(EvidenceError,'size'):
            self.files.record(self.path.name,b'1234')
    def test_fixture_exclusive_and_stable(self):
        self.files.create('append-input.tm',b'fixture')
        self.files.check_all()
        with self.assertRaises(EvidenceError):self.files.create('append-input.tm',b'other')
        self.assertEqual((self.root/'append-input.tm').read_bytes(),b'fixture')

    def test_external_process_export_receipt(self):
        # The real export is created by a separate host process, not Python's
        # fixture writer. Exercise that boundary before expensive native builds.
        for name, payload in (('baseline.tm', b''), ('mod_first_start.tm', b'[]')):
            path = self.files.fresh(name)
            subprocess.run([sys.executable, '-c',
                "from pathlib import Path; import sys; Path(sys.argv[1]).write_bytes(bytes.fromhex(sys.argv[2]))",
                str(path), payload.hex()], check=True, timeout=10)
            self.files.record(name, payload, allow_empty=not payload)
        self.files.check_all()

    @unittest.skipUnless(os.name == 'nt', 'requires Windows sharing semantics')
    def test_open_writer_refused(self):
        with self.path.open('xb') as writer:
            writer.write(b'[]'); writer.flush()
            with self.assertRaises(EvidenceError):
                self.files.record(self.path.name, b'[]')
        self.files.record(self.path.name, b'[]')
        self.files.check_all()

    def test_native_stamp_uses_file_id_and_change_not_creation_or_access(self):
        identity, basic, standard = FileId(), FileBasic(), FileStandard()
        identity.volume=7; identity.identifier[15]=1; standard.links=1
        standard.size=2; basic.attributes=32; basic.write=100; basic.change=101
        first=native_stamp(identity,basic,standard)
        basic.access=200; basic.creation=300
        self.assertEqual(native_stamp(identity,basic,standard),first)
        basic.change=102
        self.assertNotEqual(native_stamp(identity,basic,standard),first)
        basic.change=101; identity.identifier[15]=2
        self.assertNotEqual(native_stamp(identity,basic,standard),first)

    def test_native_stamp_rejects_unsafe_objects(self):
        for fault in ('zero-id','multiple-links','directory','reparse','delete-pending'):
            with self.subTest(fault=fault):
                identity,basic,standard=FileId(),FileBasic(),FileStandard()
                identity.identifier[0]=1;standard.links=1
                if fault=='zero-id':identity.identifier[0]=0
                if fault=='multiple-links':standard.links=2
                if fault=='directory':standard.directory=1
                if fault=='reparse':basic.attributes=0x400
                if fault=='delete-pending':standard.delete_pending=1
                with self.assertRaisesRegex(EvidenceError,'unsafe'):
                    native_stamp(identity,basic,standard)

if __name__=='__main__':unittest.main()
