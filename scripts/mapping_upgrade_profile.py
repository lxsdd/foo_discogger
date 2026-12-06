"""Read-only evidence of the original SDK mapping store and native legacy import.

SDK pin: 31a35947a7527826c2199491692802e3ce3d8bd7. cfg_objList.h
saves uint32 count then the tag_mappings stream overloads (tags.h).
filesystem_helper.h defines little-endian uint32 UTF-8 string sizes and
uint8 booleans. cfg_var.cpp defines the cfg_var.<GUID> key. The legacy
import reads the same row stream without a count until EOF.

No profile writes, no modification of the predecessor or Jansson, no
conversion of an empty legacy JSON export into a successful export.
"""
from contextlib import closing
from dataclasses import dataclass
import hashlib
import os
from pathlib import Path
import sqlite3
import stat
import struct
import uuid
from mapping_upgrade_oracle import (CUSTOM, GUID, MAX_BYTES, MAX_NAME, MAX_ROWS,
    MAX_SCRIPT, STAGES, Row, decode, encode, read_export, require, validate_text)
from mapping_upgrade_evidence import EvidenceFiles

KEY = 'cfg_var.F932A0A3-554C-4F4C-B908-7A3758ED2620'
CANCELLED = (Row('2e7fb390-2a85-4664-89bb-75d69a976c9e', 'QA_UPGRADE_CANCEL_Ω',
                 '%RELEASE_TITLE% / cancelled', ('1','0','0','0','0','0')), )
MAX_CONFIG_BYTES = 64 * 1024 * 1024
JANSSON_FD_SOURCE = {'dump.c':'c0fb06e785f1794d93db7d28ba9f02b85270df31',
                     'load.c':'8ae7abd12854588e8c897547eb55a0ff28b24e9a'}


@dataclass(frozen=True)
class StoredRow:
    guid: str
    name: str
    script: str
    flags: tuple  # five persisted bools; multivalue is derived, not serialized


@dataclass(frozen=True)
class ProfileSnapshot:
    path: Path
    rows: tuple
    digest: str


def stored(rows):
    return tuple(StoredRow(r.guid, r.name, r.script, r.flags[:5]) for r in rows)


def decode_profile_blob(raw):
    require(isinstance(raw, bytes) and 4 < len(raw) <= MAX_BYTES, 'invalid SDK mapping blob size')
    offset = 0
    def take(n):
        nonlocal offset
        require(0 <= n <= len(raw) - offset, 'truncated SDK mapping blob')
        start = offset
        offset += n
        return raw[start:offset]
    def u32(): return struct.unpack('<I', take(4))[0]
    def text(maximum, label, name=False):
        size = u32()
        require(size <= maximum, 'oversized SDK ' + label)
        try: value = take(size).decode('utf-8', errors='strict')
        except UnicodeError as exc: raise RuntimeError('invalid SDK ' + label + ' UTF-8') from exc
        return validate_text(value, maximum, label, name=name)
    count = u32()
    require(0 < count <= MAX_ROWS and count <= (len(raw)-4)//17, 'invalid SDK mapping count')
    rows, seen = [], set()
    for _ in range(count):
        guid = text(36, 'GUID')
        require(GUID.fullmatch(guid), 'invalid SDK mapping GUID')
        guid = str(uuid.UUID(guid))
        require(guid != str(uuid.UUID(int=0)) and guid not in seen, 'null or duplicate SDK mapping GUID')
        seen.add(guid)
        name = text(MAX_NAME, 'name', name=True)
        flags = take(5)
        require(all(v in (0,1) for v in flags), 'invalid SDK mapping boolean')
        script = text(MAX_SCRIPT, 'script')
        rows.append(StoredRow(guid,name,script,tuple(str(v) for v in flags)))
    require(offset == len(raw), 'trailing SDK mapping data')
    return tuple(rows)


def legacy_fixture():
    """The real predecessor's binary import format, not a cfg_var blob."""
    def string(s):
        b=s.encode('utf-8'); return struct.pack('<I',len(b))+b
    payload = b''.join(string(r.guid.upper()) + string(r.name) +
                       bytes(int(v) for v in r.flags[:5]) + string(r.script) for r in CUSTOM)
    require(decode_profile_blob(struct.pack('<I',len(CUSTOM))+payload) == stored(CUSTOM), 'legacy fixture roundtrip mismatch')
    return payload


def verify_rows(stage, expected, actual):
    require(len(expected) == len(actual), stage + ': persisted mapping count changed')
    for i, (a,b) in enumerate(zip(expected,actual)):
        require(a == b, f'{stage}: persisted mapping row {i} changed')


def _regular(path, limit, *, allow_empty=False):
    info = path.lstat()
    require(stat.S_ISREG(info.st_mode) and not path.is_symlink() and path.resolve(strict=True)==path
            and info.st_nlink == 1 and not getattr(info,'st_file_attributes',0)&0x400,
            'unsafe SDK profile file')
    require((allow_empty or info.st_size > 0) and info.st_size <= limit, 'invalid SDK profile file size')
    return info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns, info.st_ctime_ns


def _settled(path):
    for suffix in ('-wal','-journal','-shm'):
        other=Path(str(path)+suffix)
        if os.path.lexists(other):
            info=_regular(other,MAX_CONFIG_BYTES,allow_empty=True)
            # Immutable SQLite is safe only when all committed state is in
            # the main database. A live or uncheckpointed journal is refusal.
            require(suffix=='-shm' or info[2]==0, 'unsettled SDK profile sidecar: '+suffix)


def read_profile_snapshot(host):
    host=Path(host)
    require(host.is_absolute() and host.resolve(strict=True)==host and host.is_dir(), 'unsafe SDK profile root')
    candidates=[p for p in (host/'config.sqlite',host/'profile'/'config.sqlite') if os.path.lexists(p)]
    require(len(candidates)==1,'missing or ambiguous SDK profile database')
    path=candidates[0]
    before=_regular(path,MAX_CONFIG_BYTES)
    _settled(path)
    # No opening writable, no journal recovery, no table enumeration of
    # unrelated configuration. Schema metadata only for the known SDK table.
    with closing(sqlite3.connect(path.as_uri()+'?mode=ro&immutable=1',uri=True)) as db:
        db.execute('PRAGMA query_only=ON')
        db.execute('PRAGMA trusted_schema=OFF')
        schema=db.execute("SELECT type FROM sqlite_master WHERE name='configBlobs' COLLATE NOCASE LIMIT 2").fetchall()
        require(schema==[('table',)],'missing or ambiguous SDK configBlobs table')
        columns={row[1].casefold() for row in db.execute('PRAGMA table_info(configBlobs)')}
        require({'name','value'} <= columns,'unexpected SDK configBlobs schema: '+repr(sorted(columns)))
        rows=db.execute('SELECT typeof(value),length(value),CASE WHEN length(value)<=? THEN value END '
                        'FROM configBlobs WHERE name=? COLLATE NOCASE LIMIT 2',(MAX_BYTES,KEY)).fetchall()
        require(len(rows)==1 and rows[0][0]=='blob' and 4 < rows[0][1] <= MAX_BYTES
                and isinstance(rows[0][2],bytes) and len(rows[0][2])==rows[0][1], 'missing or invalid SDK mapping value')
        raw=rows[0][2]
    _settled(path)
    require(_regular(path,MAX_CONFIG_BYTES)==before and
            [p for p in (host/'config.sqlite',host/'profile'/'config.sqlite') if os.path.lexists(p)]==[path],
            'SDK profile changed during read')
    return ProfileSnapshot(path,decode_profile_blob(raw),hashlib.sha256(raw).hexdigest())


def legacy_json_supported(runner, arch):
    """Prove the actual pinned Jansson FD capability, not a guessed OS rule."""
    runner=Path(runner)
    require(arch in ('Win32','x64') and runner.resolve(strict=True)==runner, 'unsafe Jansson evidence root')
    for name,expected in JANSSON_FD_SOURCE.items():
        path=runner/'discogger-jansson-2.14'/'src'/name
        _regular(path,1024*1024)
        raw=path.read_bytes().replace(b'\r\n',b'\n')
        actual=hashlib.sha1(b'blob '+str(len(raw)).encode('ascii')+b'\0'+raw).hexdigest()
        require(actual==expected, 'pinned Jansson FD source mismatch: '+name)
    config=runner/f'discogger-jansson-build-{arch}'/'private_include'/'jansson_private_config.h'
    _regular(config,65536)
    lines=[line.strip() for line in config.read_text(encoding='utf-8').splitlines() if 'HAVE_UNISTD_H' in line]
    require(lines in (['#define HAVE_UNISTD_H 1'],['/* #undef HAVE_UNISTD_H */']), 'unknown Jansson FD capability')
    supported=lines==['#define HAVE_UNISTD_H 1']
    print(f'DISCOGGER_PREDECESSOR_JSON_FD_CAPABILITY arch={arch} supported={supported}',flush=True)
    return supported


def read_native_profile(host):
    require(os.name=='nt' and os.environ.get('GITHUB_ACTIONS')=='true','native SDK profile runner only')
    runner=Path(os.environ['RUNNER_TEMP']).resolve(strict=True)
    require(Path(host).is_relative_to(runner) and (Path(host)/'portable_mode_enabled').is_file(), 'SDK profile outside disposable portable host')
    return read_profile_snapshot(host)


class PersistedMappingHost:
    """Five exact clean host starts: baseline, legacy append, restart, mod x2.

    Original JSON failure is recorded as such; old stored rows are read only
    after verified shutdown. Both mod exports are required, not optional.
    """
    def __init__(self, package, root, old_hash, new_hash, *, dialog_factory, profile_reader, legacy_json_supported):
        require(old_hash!=new_hash and all(isinstance(h,str) and len(h)==64 and all(c in '0123456789abcdef' for c in h) for h in (old_hash,new_hash)), 'invalid exact DLL identity')
        self.package,self.root=package,Path(root).resolve(strict=True)
        self.hashes=(old_hash,old_hash,new_hash,new_hash)
        self.dialog_factory,self.profile_reader=dialog_factory,profile_reader
        require(type(legacy_json_supported) is bool, 'unknown predecessor JSON FD capability')
        self.legacy_json_supported=legacy_json_supported;self.legacy_gui_expected=None
        self.count=0;self.failed=False;self.inspected=False
        self.profile_path=None;self.expected=None;self.mod_export=None
        self.fixture=None;self.fixture_bytes=None
        self.files=EvidenceFiles(self.root)
        self.last_snapshot=None
        self.profile_host=None
        self.probes_complete=False

    def run(self, exe, folders, databases, dll_hash, export_name, action):
        self.package.no_host()
        self.files.check_all()
        require(self.profile_host is None or self.profile_host==exe.parent,'SDK host root changed')
        self.profile_host=exe.parent
        if self.last_snapshot is not None:
            require(self.profile_reader(self.profile_host)==self.last_snapshot,'SDK mapping profile changed between clean starts')
        self.files.fresh(export_name)
        predecessor=dll_hash==self.hashes[0]
        self.inspected=False
        observed=[]
        def inspect(proc):
            require(not self.failed and not self.inspected,'repeated mapping inspection callback')
            dialog=self.dialog_factory(self.package,self.root,exe,proc)
            observed.append(self.files.record(export_name,action(dialog),allow_empty=predecessor and not self.legacy_json_supported))
            if self.count==2:
                self.probe_mod_dialog(dialog,observed[0])
            self.inspected=True
        result=self.package.start_and_check(exe,folders,databases,dll_hash,inspect=inspect)
        require(self.inspected and len(observed)==1,'missing mapping inspection callback')
        self.package.no_host()
        try:
            self.files.check_all()
        except RuntimeError as exc:
            raise RuntimeError('native mapping evidence changed across shutdown: '+str(exc)) from exc
        snapshot=self.profile_reader(exe.parent)
        require(self.profile_path is None or snapshot.path==self.profile_path,'SDK mapping profile relocated')
        self.profile_path=snapshot.path
        self.last_snapshot=snapshot
        return result,snapshot,observed[0]

    def probe_mod_dialog(self, dialog, raw):
        expected=decode(raw)
        verify_rows('mod_first_start', self.expected, stored(expected))
        require(not any(a.guid==b.guid or a.name.casefold()==b.name.casefold()
                        for a in expected for b in CANCELLED), 'cancel fixture already present')
        require(len(expected)<MAX_ROWS,'cancel fixture exceeds row bound')
        # The predecessor fixture is a binary legacy stream. Exercise the
        # mod JSON import path using separate, fresh JSON inputs instead.
        duplicate=self.files.create('duplicate-input.tm',encode(CUSTOM))
        cancel=self.files.create('cancel-input.tm',encode(CANCELLED))
        for path, prefix, changed, pending in ((duplicate,'duplicate',False,expected),
                                                (cancel,'cancel',True,expected+CANCELLED)):
            self.files.check_all()
            name=prefix+'-pending.tm'
            self.files.fresh(name)
            observed=self.files.record(name,dialog.append_and_cancel(path,name,changed=changed))
            require(decode(observed)==pending,prefix+': pending mapping differs')
            self.files.check_all()
            name=prefix+'-reopened.tm'
            self.files.fresh(name)
            reopened=self.files.record(name,dialog.export_fresh(name))
            require(decode(reopened)==expected,prefix+': reopened mapping differs')
        self.probes_complete=True

    def check_export(self, stage, raw, expected, *, predecessor=False):
        require(isinstance(raw,bytes),'invalid native mapping export receipt')
        if predecessor and raw==b'':
            require(not self.legacy_json_supported,'unexpected empty predecessor JSON export')
            print('DISCOGGER_PREDECESSOR_JSON_EXPORT=UNAVAILABLE_EMPTY stage='+stage,flush=True)
            return
        actual=decode(raw)
        verify_rows(stage,expected,stored(actual))
        if stage=='predecessor_baseline':
            self.legacy_gui_expected=actual+CUSTOM
        elif self.legacy_gui_expected is not None:
            require(actual==self.legacy_gui_expected, 'mapping differs from available predecessor GUI export')
        elif predecessor:
            self.legacy_gui_expected=actual
        if not predecessor:
            require(all(r.flags[5]=='0' for r in actual if r.guid in {v.guid for v in CUSTOM}), 'unexpected custom multivalue policy')
            require(self.mod_export is None or self.mod_export==actual, 'mod GUI mapping export changed on restart')
            self.mod_export=actual
        print('DISCOGGER_MAPPING_JSON_EXPORT=PASS stage='+stage,flush=True)

    def __call__(self,exe,folders,databases,expected_dll):
        if self.failed or self.count>=len(STAGES) or expected_dll!=self.hashes[self.count]:
            self.failed=True;require(False,'unexpected native mapping host stage/hash')
        try:
            if self.count==0:
                baseline_result,base,raw=self.run(exe,folders,databases,expected_dll,'baseline.tm',lambda d:d.export_legacy_probe('baseline.tm'))
                self.check_export('predecessor_baseline',raw,base.rows,predecessor=True)
                custom=stored(CUSTOM)
                require(len(base.rows)+len(custom)<=MAX_ROWS and not ({r.guid for r in base.rows}&{r.guid for r in custom})
                        and not ({r.name.casefold() for r in base.rows}&{r.name.casefold() for r in custom}), 'legacy fixture collides with real baseline')
                self.expected=base.rows+custom
                self.fixture_bytes=legacy_fixture()
                self.fixture=self.files.create('append-input.tm',self.fixture_bytes)
                print('DISCOGGER_MAPPING_BASELINE_PROFILE=PASS rows='+str(len(base.rows)),flush=True)
            stage=STAGES[self.count]
            def action(dialog):
                if self.count==0:dialog.append_and_apply(self.fixture)
                if self.count<2:return dialog.export_legacy_probe(stage+'.tm')
                return dialog.export_fresh(stage+'.tm')
            require(self.fixture is not None and read_export(self.fixture,self.root)==self.fixture_bytes,'legacy import fixture changed')
            self.files.check_all()
            result,snapshot,raw=self.run(exe,folders,databases,expected_dll,stage+'.tm',action)
            if self.count==0:require(result==baseline_result,'Discogger baseline database relocated')
            verify_rows(stage,self.expected,snapshot.rows)
            self.check_export(stage,raw,self.expected,predecessor=self.count<2)
            require(read_export(self.fixture,self.root)==self.fixture_bytes,'legacy import fixture changed during native stage')
        except BaseException:
            self.failed=True;raise
        self.count+=1
        print('DISCOGGER_MAPPING_UPGRADE_STAGE='+stage+' PASS profile_sha256='+snapshot.digest,flush=True)
        return result

    def complete(self):
        require(not self.failed and self.count==len(STAGES) and self.expected is not None and self.mod_export is not None,
                'native persisted mapping sequence incomplete')
        require(self.probes_complete and len(self.files.records)==12,'incomplete no-op/cancel evidence')
        try:
            self.package.no_host()
            self.files.check_all()
            require(self.profile_reader(self.profile_host)==self.last_snapshot,'final SDK mapping profile changed')
        except BaseException:
            self.failed=True;raise
        print('DISCOGGER_MAPPING_EVIDENCE_FILES=PASS count=12',flush=True)
        print('DISCOGGER_MAPPING_DIALOG_NOOP_CANCEL=PASS',flush=True)
        return True
