"""Runner-local two-binary upgrade rehearsal. No user media or public artifacts."""
from contextlib import closing
import importlib.util
import json
import os
from pathlib import Path
import re
import sqlite3
import struct
import subprocess
import sys
import tempfile
from mapping_upgrade_host import MappingUpgradeHost
from mapping_upgrade_profile import legacy_json_supported

spec = importlib.util.spec_from_file_location('package_host', Path(__file__).with_name('host-discogger-package.py'))
package_host = importlib.util.module_from_spec(spec)
spec.loader.exec_module(package_host)

BASE_SHA = '65d99aa91059a1dab4ed627422eab1bcb84d4b0a'
BASE_TREE = '09cb80603d47d8799e7ee9cd58571c18545d71c1'
BASE_VERSION = '1.0.22.3'
MOD_VERSION = '1.0.22.112'
MEMBERS = package_host.MEMBERS
DB = package_host.DB
require = package_host.require
digest = package_host.digest
MACHINES = {'Win32': 0x14C, 'x64': 0x8664}
MARKERS = ('DISCOGGER_QA_RUNNER', 'DISCOGGER_QA_MEDIA_DIR', 'DISCOGGER_NATIVE_JSON_ROLLBACK_QA', 'DISCOGGER_NATIVE_PROFILE_MIGRATION_QA')
# The original DB stores command labels as text even though cmd_id has INT affinity.
# Use one genuine recognized row per history family, not a row ignored by recharge_history.
HISTORY = (
    (38012673, 'synthetic release', '2026-01-01 00:00:00', 'process_release_callback', '', 1, 'synthetic artist'),
    (0, '', '2026-01-01 00:00:01', 'search_artist_process_callback', 'synthetic artist', 1, 'synthetic artist'),
    (0, '', '2026-01-01 00:00:02', 'search_query', 'artist=synthetic', 12345, 'synthetic query'),
    (0, '', '2026-01-01 00:00:03', 'filter button', 'synthetic filter', 0, ''),
)


def clean_dll(data, arch):
    require(arch in MACHINES, 'unknown architecture')
    require(len(data) >= 512 and data[:2] == b'MZ', 'invalid upgrade DLL DOS header')
    pe = struct.unpack_from('<I', data, 60)[0]
    require(64 <= pe <= len(data)-24 and data[pe:pe+4] == b'PE\0\0', 'invalid upgrade DLL PE header')
    require(struct.unpack_from('<H', data, pe+4)[0] == MACHINES[arch], 'incorrect upgrade DLL machine')
    require(struct.unpack_from('<H', data, pe+22)[0] & 0x2000, 'upgrade input is not a DLL')
    require(not any(m.encode() in data or m.encode('utf-16le') in data for m in MARKERS), 'QA marker in upgrade DLL')


def exact_inventory(folder, manifest, arch):
    require(isinstance(manifest, dict), 'wrong predecessor provenance')
    require(manifest.get('source_sha') == BASE_SHA and manifest.get('source_tree') == BASE_TREE and
            manifest.get('version') == BASE_VERSION and manifest.get('architecture') == arch and
            manifest.get('clean_nonqa') is True, 'wrong predecessor provenance')
    hashes = manifest.get('members', {})
    require(isinstance(hashes, dict) and set(hashes) == set(MEMBERS) and {p.name for p in folder.iterdir()} == set(MEMBERS), 'wrong predecessor inventory')
    result = {}
    for name in MEMBERS:
        file = folder / name
        require(file.is_file() and not file.is_symlink() and file.resolve() == file.absolute(), 'unsafe predecessor member')
        data = file.read_bytes()
        require(data and re.fullmatch(r'[0-9a-f]{64}', hashes[name]) and digest(data) == hashes[name], 'predecessor member hash mismatch')
        result[name] = data
    clean_dll(result[MEMBERS[0]], arch)
    return result


def history_rows(db_path):
    with closing(sqlite3.connect(db_path.resolve().as_uri()+'?mode=ro', uri=True)) as db:
        require(db.execute('PRAGMA quick_check').fetchall() == [('ok',)], 'upgrade profile integrity failure')
        return db.execute('SELECT id,release_id,title,date,cmd_id,cmd_text,artist_id,artist_name FROM history_releases ORDER BY id').fetchall()


def add_history(db_path):
    with closing(sqlite3.connect(db_path)) as db:
        db.executemany('INSERT INTO history_releases(release_id,title,date,cmd_id,cmd_text,artist_id,artist_name) VALUES(?,?,?,?,?,?,?)', HISTORY)
        db.commit()
    result = history_rows(db_path)
    require(all(sum(tuple(row[1:]) == expected for row in result) == 1 for expected in HISTORY),
            'synthetic history families were not persisted')
    return result


def verify_members(folder, data):
    require({p.name for p in folder.iterdir()} == set(MEMBERS), 'unexpected extracted package inventory')
    require(all((folder / name).is_file() and not (folder / name).is_symlink() and
                (folder / name).resolve() == (folder / name).absolute() and
                (folder / name).read_bytes() == data[name] for name in MEMBERS), 'extracted package member changed')


def replace_members(folders, old, new, *, seed_mirrors=()):
    # Only the disposable package installation, never a profile database.
    # Validate all layouts before replacing either of them.
    for folder in folders:
        verify_members(folder, old)
    package_host.seed_paths(folders, seed_mirrors, old)
    for folder, names in [(folder, MEMBERS) for folder in folders] + [(mirror, (DB,)) for mirror in seed_mirrors]:
        for name in names:
            path = folder / name
            with tempfile.NamedTemporaryFile(dir=folder, prefix='.upgrade-', delete=False) as stream:
                stage = Path(stream.name)
                stream.write(new[name])
            try:
                require(stage.read_bytes() == new[name], 'upgrade staging readback failed')
                os.replace(stage, path)
            finally:
                stage.unlink(missing_ok=True)
    for folder in folders:
        verify_members(folder, new)
    package_host.verify_seed_mirrors(seed_mirrors, new)


def exercise_upgrade(exe, folders, databases, old, new, *, start=package_host.start_and_check, guard=package_host.no_host, seed_mirrors=()):
    require(set(old) == set(new) == set(MEMBERS), 'wrong upgrade member inventory')
    old_hash, new_hash = digest(old[MEMBERS[0]]), digest(new[MEMBERS[0]])
    require(old_hash != new_hash, 'predecessor and mod DLL are identical')
    guard()
    require(package_host.observed_database(databases) is None, 'upgrade requires a fresh disposable profile')
    for folder in folders:
        package_host.materialize(folder, old)
    package_host.write_seed_mirrors(seed_mirrors, old)
    # Actual old DLL initializes the profile; no pre-seeding of user state.
    print('DISCOGGER_UPGRADE_STAGE=predecessor_first_start', flush=True)
    profile = start(exe, folders, databases, old_hash)
    require(package_host.observed_database(databases) == profile, 'predecessor profile missing or ambiguous')
    with tempfile.TemporaryDirectory(dir=exe.parent.parent) as temp:
        template = Path(temp) / DB
        template.write_bytes(old[DB])
        require(package_host.credit_rows(profile) == package_host.credit_rows(template) and
                history_rows(profile) == history_rows(template), 'predecessor initialization differs from seed')
    custom_credit = package_host.add_credit(profile)
    custom_history = add_history(profile)
    print('DISCOGGER_UPGRADE_STAGE=predecessor_restart', flush=True)
    require(start(exe, folders, databases, old_hash) == profile, 'predecessor profile relocated')
    require(package_host.credit_rows(profile) == custom_credit and history_rows(profile) == custom_history,
            'predecessor lost synthetic user state')
    guard()
    before = digest(profile.read_bytes())
    replace_members(folders, old, new, seed_mirrors=seed_mirrors)
    require(digest(profile.read_bytes()) == before, 'package replacement modified profile before startup')
    print('DISCOGGER_UPGRADE_STAGE=mod_first_start', flush=True)
    require(start(exe, folders, databases, new_hash) == profile, 'upgrade profile relocated')
    require(package_host.credit_rows(profile) == custom_credit and history_rows(profile) == custom_history,
            'upgrade lost synthetic user state')
    print('DISCOGGER_UPGRADE_STAGE=mod_restart', flush=True)
    require(start(exe, folders, databases, new_hash) == profile, 'mod restart profile relocated')
    require(package_host.credit_rows(profile) == custom_credit and history_rows(profile) == custom_history,
            'mod restart lost synthetic user state')
    guard()
    require(package_host.observed_database(databases) == profile, 'upgrade database identity changed')
    for folder in folders:
        verify_members(folder, new)
    package_host.verify_seed_mirrors(seed_mirrors, new)


def version(path):
    # Avoid interpolating paths into a PowerShell command string.
    env = dict(os.environ, DISCOGGER_UPGRADE_VERSION_FILE=str(path))
    result = subprocess.check_output(['pwsh','-NoProfile','-NonInteractive','-Command',
        "$ErrorActionPreference='Stop'; [Diagnostics.FileVersionInfo]::GetVersionInfo($env:DISCOGGER_UPGRADE_VERSION_FILE).FileVersion"],
        env=env, text=True, timeout=20).strip()
    return result


def main(arch, package, archive_hash, dll_hash, db_hash):
    require(os.name == 'nt' and os.environ.get('GITHUB_ACTIONS') == 'true', 'Windows runner only')
    require(not any(os.environ.get(key) for key in ('DISCOGS_OAUTH_CONSUMER_KEY','DISCOGS_OAUTH_CONSUMER_SECRET',
             'DISCOGS_OAUTH_ACCESS_TOKEN','DISCOGS_OAUTH_TOKEN_SECRET','DISCOGGER_QA_MEDIA_DIR')), 'upgrade must not inherit credentials or QA state')
    runner = Path(os.environ['RUNNER_TEMP']).resolve(strict=True)
    require(package.resolve(strict=True).is_relative_to(runner), 'mod package outside runner temp')
    predecessor = runner / 'discogger-upgrade-predecessor' / arch
    require(predecessor.resolve(strict=True).is_relative_to(runner), 'predecessor outside runner temp')
    metadata = predecessor / 'manifest.json'
    old_folder = predecessor / 'members'
    old = exact_inventory(old_folder, json.loads(metadata.read_text(encoding='utf-8-sig')), arch)
    new = package_host.unpack(package, archive_hash, dll_hash, db_hash, arch)
    clean_dll(new[MEMBERS[0]], arch)
    require(version(old_folder / MEMBERS[0]) == BASE_VERSION, 'incorrect predecessor version resource')
    installer = package_host.installer_path(runner, arch)
    package_host.no_host()
    with tempfile.TemporaryDirectory(prefix='discogger-two-binary-upgrade-', dir=runner) as temp:
        root = Path(temp).resolve()
        mod_dll = root / MEMBERS[0]
        mod_dll.write_bytes(new[MEMBERS[0]])
        require(version(mod_dll) == MOD_VERSION, 'incorrect mod version resource')
        mod_dll.unlink()
        host = root / 'host'
        subprocess.run([str(installer), '/S', f'/D={host}'], check=True, timeout=60)
        exe = host / 'foobar2000.exe'
        require(exe.is_file() and package_host.pe_machine(exe) == MACHINES[arch], 'wrong original host executable')
        (host / 'portable_mode_enabled').touch(exist_ok=True)
        folders, databases, seed_mirrors = package_host.native_package_layout(host, arch)
        for db in databases:
            db.parent.mkdir(parents=True, exist_ok=True)
        mapping_root = root / "mapping-evidence"
        mapping_root.mkdir()
        mapping_host = MappingUpgradeHost(package_host, mapping_root, digest(old[MEMBERS[0]]), digest(new[MEMBERS[0]]),
                                          legacy_json_supported=legacy_json_supported(runner, arch))
        exercise_upgrade(exe, folders, databases, old, new, start=mapping_host, seed_mirrors=seed_mirrors)
        require(mapping_host.complete(), "incomplete two-binary mapping qualification")
    print(f'DISCOGGER_TWO_BINARY_MAPPING_UPGRADE_{arch}=PASS five_clean_starts four_stages persisted_rows six_required_mod_json_exports exact_dlls restart_preservation noop_cancel twelve_evidence_files', flush=True)
    print(f'DISCOGGER_TWO_BINARY_DATABASE_UPGRADE_{arch}=PASS predecessor={BASE_SHA} mod={os.environ.get("SOURCE_SHA", os.environ["GITHUB_SHA"])} credits_and_history_preserved')


def selftest():
    import unittest
    suite = unittest.defaultTestLoader.discover(str(Path(__file__).parent), pattern="test_mapping_upgrade_*.py")
    require(suite.countTestCases() >= 137, "missing mapping upgrade regressions")
    require(unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful(), "mapping upgrade regressions failed")
    def image(arch, marker=b''):
        data = bytearray(512)
        data[:2] = b'MZ'; struct.pack_into('<I', data,60,128); data[128:132] = b'PE\0\0'
        struct.pack_into('<H',data,132,MACHINES[arch]); struct.pack_into('<H',data,150,0x2000)
        data[200:200+len(marker)] = marker
        return bytes(data)
    def reject(action, expected):
        try: action()
        except RuntimeError as exc:
            assert expected in str(exc), (str(exc), expected)
        else: raise AssertionError('unsafe upgrade accepted: '+expected)
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp).resolve()
        seed = root / DB
        with closing(sqlite3.connect(seed)) as db:
            db.execute('CREATE TABLE def_credit(id INTEGER PRIMARY KEY,name TEXT,tagtype TEXT,"desc" TEXT,titleformat TEXT)')
            db.execute('INSERT INTO def_credit VALUES(1,"seed",NULL,NULL,"x")')
            db.execute('CREATE TABLE history_releases(id INTEGER PRIMARY KEY,release_id INT,title TEXT,date TEXT,cmd_id INT,cmd_text TEXT,artist_id INT,artist_name TEXT)')
            db.commit()
        updated_seed = root / 'updated-seed.db'
        updated_seed.write_bytes(seed.read_bytes())
        with closing(sqlite3.connect(updated_seed)) as db:
            db.execute('UPDATE def_credit SET name=? WHERE id=1', ('updated seed',))
            db.commit()
        require(updated_seed.read_bytes() != seed.read_bytes(), 'synthetic upgrade seeds must differ')
        for arch in MACHINES:
            old = {name:(seed.read_bytes() if name==DB else image(arch,b'old') if name==MEMBERS[0] else b'old resource') for name in MEMBERS}
            new = {name:(updated_seed.read_bytes() if name==DB else image(arch,b'new') if name==MEMBERS[0] else b'new resource') for name in MEMBERS}
            folder = root / arch / 'members'
            package_host.materialize(folder, old)
            metadata = {'source_sha':BASE_SHA,'source_tree':BASE_TREE,'version':BASE_VERSION,'architecture':arch,'clean_nonqa':True,'members':{n:digest(old[n]) for n in MEMBERS}}
            assert exact_inventory(folder,metadata,arch)==old
            for key, bad in [('source_sha','0'*40),('source_tree','0'*40),('version',MOD_VERSION),('architecture','wrong'),('clean_nonqa',False)]:
                reject(lambda: exact_inventory(folder,dict(metadata,**{key:bad}),arch),'wrong predecessor provenance')
            reject(lambda: exact_inventory(folder,dict(metadata,members={}),arch),'wrong predecessor inventory')
            reject(lambda: clean_dll(image('x64' if arch=='Win32' else 'Win32'),arch),'incorrect upgrade DLL machine')
            reject(lambda: clean_dll(image(arch,MARKERS[0].encode()),arch),'QA marker')
            reject(lambda: clean_dll(image(arch,MARKERS[3].encode('utf-16le')),arch),'QA marker')
            (folder/MEMBERS[1]).write_bytes(b'tampered')
            reject(lambda: exact_inventory(folder,metadata,arch),'predecessor member hash mismatch')
            (folder/MEMBERS[1]).write_bytes(old[MEMBERS[1]])
            def run(label, fault=None, module_root=0, database_root=1, single=False):
                host = root / arch / label / 'host'; host.mkdir(parents=True)
                mirrors = []
                if single:
                    folders, databases, mirrors = package_host.native_package_layout(host, arch)
                else:
                    roots = (host,host/'profile')
                    folders = [p/'user-components'/'foo_discogger' for p in roots]
                    databases = [p/'configuration'/DB for p in roots]
                for db in databases: db.parent.mkdir(parents=True)
                observed = []
                def start(exe, dirs, dbs, dll_hash):
                    profile = dbs[database_root]; observed.append(dll_hash)
                    assert dirs==folders and dbs==databases
                    source=dirs[0] if single else dirs[module_root]
                    require(digest((source/MEMBERS[0]).read_bytes())==dll_hash, 'wrong simulated loaded DLL')
                    if single:
                        require(len(list(host.rglob(MEMBERS[0]))) == 1, 'duplicate simulated upgrade DLL')
                        package_host.verify_seed_mirrors(mirrors, old if len(observed)<=2 else new)
                    seed_source = mirrors[0] if single and profile.parent.parent != source.parent.parent else source
                    if not profile.exists(): profile.write_bytes((seed_source/DB).read_bytes())
                    if single and len(observed)==2 and fault=='seed-tampered': (mirrors[0]/DB).write_bytes(b'tampered')
                    if single and len(observed)==2 and fault=='seed-extra-dll': (mirrors[0]/MEMBERS[0]).write_bytes(old[MEMBERS[0]])
                    if len(observed)==3 and fault=='reset': profile.write_bytes((source/DB).read_bytes())
                    if len(observed)==3 and fault=='history':
                        with closing(sqlite3.connect(profile)) as db: db.execute('DELETE FROM history_releases'); db.commit()
                    if len(observed)==3 and fault in {row[3] for row in HISTORY}:
                        with closing(sqlite3.connect(profile)) as db:
                            db.execute('DELETE FROM history_releases WHERE cmd_id=?', (fault,)); db.commit()
                    if len(observed)==3 and fault=='credit':
                        with closing(sqlite3.connect(profile)) as db: db.execute('DELETE FROM def_credit'); db.commit()
                    if len(observed)==3 and fault=='relocate':
                        destination=dbs[1-database_root]; profile.rename(destination); return destination
                    if len(observed)==4 and fault=='restart': profile.write_bytes((source/DB).read_bytes())
                    return profile
                exercise_upgrade(host/'foobar2000.exe',folders,databases,old,old if fault=='same' else new,start=start,guard=lambda:None,seed_mirrors=mirrors)
                assert observed==[digest(old[MEMBERS[0]])]*2+[digest(new[MEMBERS[0]])]*2
            for i in range(2):
                for j in range(2): run(f'positive-{i}-{j}',module_root=i,database_root=j)
            for j in range(2): run(f'single-positive-{j}', database_root=j, single=True)
            reject(lambda: run('single-seed-tampered', 'seed-tampered', single=True), 'alternate seed readback mismatch')
            reject(lambda: run('single-seed-extra-dll', 'seed-extra-dll', single=True), 'only the database template')
            for fault, expected in [('reset','upgrade lost'),('history','upgrade lost'),('credit','upgrade lost'),('relocate','upgrade profile relocated'),('restart','mod restart lost'),('same','identical')]:
                reject(lambda:run(fault,fault),expected)
            for row in HISTORY:
                reject(lambda:run('lost-'+row[3],row[3]),'upgrade lost')
    print('PASS: two-binary upgrade rehearsal, 12 positive/24 negative sequence cases, four real history families, pinned manifest and DLL rejection (simulated host boundary)')


if __name__ == '__main__':
    if sys.argv[1:] == ['--selftest']: selftest()
    else:
        require(len(sys.argv)==6 and sys.argv[1] in MACHINES, 'expected architecture, package, archive/DLL/database hashes')
        main(sys.argv[1],Path(sys.argv[2]),*sys.argv[3:])
