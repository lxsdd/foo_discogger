"""Independent fixtures for SDK serialization and read-only database evidence."""
from dataclasses import replace
from contextlib import closing
from pathlib import Path
import hashlib
import os
import sqlite3
import struct
import tempfile
import unittest
from unittest.mock import patch
from mapping_upgrade_oracle import CUSTOM, MAX_BYTES
from mapping_upgrade_profile import KEY, decode_profile_blob, legacy_fixture, legacy_json_supported, read_profile_snapshot, stored
from test_mapping_upgrade_oracle import BASE


def pack_row(row):
    fields=(row.guid.upper(),row.name,row.script)
    a,b,d=(v.encode('utf-8') for v in fields)
    return (len(a).to_bytes(4,'little')+a+len(b).to_bytes(4,'little')+b+
            bytes(int(v) for v in row.flags[:5])+len(d).to_bytes(4,'little')+d)


def blob(rows=BASE):
    return len(rows).to_bytes(4,'little')+b''.join(pack_row(r) for r in rows)


def create_store(path, value=None, *, key=KEY):
    path.parent.mkdir(parents=True,exist_ok=True)
    db=sqlite3.connect(path)
    try:
        db.execute('CREATE TABLE IF NOT EXISTS configBlobs (name TEXT PRIMARY KEY, value BLOB)')
        db.execute('INSERT OR REPLACE INTO configBlobs VALUES (?,?)',(key,blob() if value is None else value))
        db.commit()
    finally:db.close()


class BlobTests(unittest.TestCase):
    def test_exact_sdk_layout_unicode_and_flags(self):
        self.assertEqual(decode_profile_blob(blob(BASE+CUSTOM)),stored(BASE+CUSTOM))
        self.assertEqual(legacy_fixture(),b''.join(pack_row(r) for r in CUSTOM))
    def test_manual_golden(self):
        raw=b'\x01\x00\x00\x00\x24\x00\x00\x00CCCCCCCC-1111-2222-3333-444444444444\x05\x00\x00\x00TITLE\x01\x00\x00\x00\x00\x0d\x00\x00\x00%TRACK_TITLE%'
        self.assertEqual(decode_profile_blob(raw),stored(BASE[:1]))
    def test_truncation_at_every_offset(self):
        raw=blob(BASE+CUSTOM)
        for n in range(len(raw)):
            with self.subTest(n=n),self.assertRaises(RuntimeError):decode_profile_blob(raw[:n])
    def test_invalid_count_and_trailing(self):
        for raw in (b'\0'*4+blob()[4:],struct.pack('<I',4097)+blob()[4:],struct.pack('<I',2)+blob()[4:],blob()+b'x',b'x'*(MAX_BYTES+1)):
            with self.subTest(prefix=raw[:12]),self.assertRaises(RuntimeError):decode_profile_blob(raw)
    def test_invalid_strings_guid_and_bool(self):
        good=BASE[0]
        for r in (replace(good,guid='0'*36),replace(good,guid='00000000-0000-0000-0000-000000000000'),replace(good,name=''),replace(good,name='x\0y'),replace(good,name='x'*1025),replace(good,script='x\0y'),replace(good,flags=('2',*good.flags[1:]))):
            with self.subTest(field=str(r)[:100]),self.assertRaises(RuntimeError):decode_profile_blob(blob((r,)))
        raw=bytearray(blob((good,))); raw[48]=0xff
        with self.assertRaises(RuntimeError):decode_profile_blob(bytes(raw))
    def test_duplicate_identity_rejected(self):
        with self.assertRaisesRegex(RuntimeError,'duplicate'):decode_profile_blob(blob((BASE[0],BASE[0])))


class StoreTests(unittest.TestCase):
    def setUp(self):
        t=tempfile.TemporaryDirectory();self.addCleanup(t.cleanup)
        self.host=Path(t.name).resolve();self.path=self.host/'profile'/'config.sqlite'
    def test_both_layouts_readonly_and_case(self):
        for path in (self.path,self.host/'config.sqlite'):
            create_store(path,key=KEY.lower())
            before=path.read_bytes();files=set(self.host.rglob('*'))
            actual=read_profile_snapshot(self.host)
            self.assertEqual((actual.path,actual.rows,actual.digest),(path,stored(BASE),hashlib.sha256(blob()).hexdigest()))
            self.assertEqual(path.read_bytes(),before)
            self.assertEqual(set(self.host.rglob('*')),files)
            path.unlink()
    def test_missing_and_duplicate_profile(self):
        with self.assertRaisesRegex(RuntimeError,'missing or ambiguous'):read_profile_snapshot(self.host)
        create_store(self.path);create_store(self.host/'config.sqlite')
        with self.assertRaisesRegex(RuntimeError,'missing or ambiguous'):read_profile_snapshot(self.host)
    def test_missing_wrong_type_or_duplicate_key(self):
        create_store(self.path,key='other')
        with self.assertRaisesRegex(RuntimeError,'missing or invalid'):read_profile_snapshot(self.host)
        create_store(self.path,'not bytes')
        with self.assertRaisesRegex(RuntimeError,'missing or invalid'):read_profile_snapshot(self.host)
        create_store(self.path);create_store(self.path,key=KEY.lower())
        with self.assertRaisesRegex(RuntimeError,'missing or invalid'):read_profile_snapshot(self.host)
    def test_unsettled_wal_and_journal(self):
        create_store(self.path)
        for suffix in ('-wal','-journal'):
            p=Path(str(self.path)+suffix);p.write_bytes(b'pending')
            with self.subTest(suffix=suffix),self.assertRaisesRegex(RuntimeError,'unsettled'):read_profile_snapshot(self.host)
            self.assertEqual(p.read_bytes(),b'pending');p.unlink()
    def test_empty_sidecars_and_stale_shm(self):
        create_store(self.path)
        for suffix in ('-wal','-journal','-shm'):
            Path(str(self.path)+suffix).write_bytes(b'shm' if suffix=='-shm' else b'')
        self.assertEqual(read_profile_snapshot(self.host).rows,stored(BASE))
    def test_linked_profile_refused(self):
        create_store(self.path)
        try:os.link(self.path,self.host/'duplicate')
        except OSError:self.skipTest('hardlink unavailable')
        with self.assertRaisesRegex(RuntimeError,'unsafe'):read_profile_snapshot(self.host)
    def test_schema_refused_without_other_data(self):
        self.path.parent.mkdir()
        with closing(sqlite3.connect(self.path)) as db:
            db.execute('CREATE TABLE configBlobs (unexpected TEXT)')
            db.commit()
        with self.assertRaisesRegex(RuntimeError,'unexpected SDK'):read_profile_snapshot(self.host)
    def test_bad_blob_refused(self):
        create_store(self.path,b'broken bytes')
        with self.assertRaises(RuntimeError):read_profile_snapshot(self.host)


class DependencyTests(unittest.TestCase):
    def setUp(self):
        t=tempfile.TemporaryDirectory();self.addCleanup(t.cleanup);self.root=Path(t.name).resolve()
        self.src=self.root/'discogger-jansson-2.14'/'src';self.src.mkdir(parents=True)
        self.expected={}
        for name in ('dump.c','load.c'):
            raw=(name+' synthetic bytes\n').encode();(self.src/name).write_bytes(raw)
            self.expected[name]=hashlib.sha1(b'blob '+str(len(raw)).encode()+b'\0'+raw).hexdigest()
        self.config=self.root/'discogger-jansson-build-Win32'/'private_include'/'jansson_private_config.h';self.config.parent.mkdir(parents=True)
        p=patch('mapping_upgrade_profile.JANSSON_FD_SOURCE',self.expected);p.start();self.addCleanup(p.stop)
    def test_supported_and_unavailable(self):
        for raw,expected in (('#define HAVE_UNISTD_H 1',True),('/* #undef HAVE_UNISTD_H */',False)):
            self.config.write_text(raw,encoding='utf-8');self.assertEqual(legacy_json_supported(self.root,'Win32'),expected)
    def test_unknown_capability_refused(self):
        for raw in ('','#define HAVE_UNISTD_H 0','#define HAVE_UNISTD_H 1\n/* #undef HAVE_UNISTD_H */'):
            self.config.write_text(raw,encoding='utf-8')
            with self.subTest(raw=raw),self.assertRaisesRegex(RuntimeError,'unknown Jansson|invalid SDK profile file size'):legacy_json_supported(self.root,'Win32')
    def test_changed_dependency_refused(self):
        self.config.write_text('/* #undef HAVE_UNISTD_H */',encoding='utf-8');(self.src/'dump.c').write_bytes(b'changed')
        with self.assertRaisesRegex(RuntimeError,'source mismatch'):legacy_json_supported(self.root,'Win32')

if __name__=='__main__':unittest.main()
