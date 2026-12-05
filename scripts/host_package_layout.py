"""One actual archive DLL per disposable pinned foobar2000 installation.

The observed 2.26.1 module roots differ by architecture. Discogger's original
core_api::pathInProfile lookup is independent, so the alternate layout gets
only the database template (never another DLL or a configuration DB).
"""
from pathlib import Path
import tempfile

DB = 'foo_discogger.dll.db'
DLL = 'foo_discogger.dll'
# Evidence: exact 3f8445cf run 47559911829, clean archive, module roots 0/1.
MODULE_ROOT = {'Win32': 0, 'x64': 1}
COMPONENT_DIR = {'Win32': 'user-components', 'x64': 'user-components-x64'}


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def native_package_layout(host, arch):
    host = Path(host)
    require(host.is_absolute() and host.resolve(strict=True) == host and host.is_dir(),
            'unsafe portable host root')
    require(arch in MODULE_ROOT, 'unknown native package architecture')
    roots = (host, host / 'profile')
    require(all(p.resolve() == p and not p.is_symlink() for p in roots), 'linked portable profile root')
    layouts = [p / COMPONENT_DIR[arch] / 'foo_discogger' for p in roots]
    require(all(p.resolve() == p and not p.exists() and not p.is_symlink() for p in layouts),
            'package layout not fresh')
    index = MODULE_ROOT[arch]
    databases = [p / 'configuration' / DB for p in roots]
    require(all(p.resolve() == p and not p.exists() and not p.is_symlink() for p in databases),
            'profile database not fresh')
    print(f'DISCOGGER_SINGLE_ARCHIVE_LAYOUT arch={arch} module_root={index} seed_only_root={1-index}', flush=True)
    return [layouts[index]], databases, [layouts[1-index]]


def verify_seed_mirrors(mirrors, data):
    for folder in mirrors:
        require(folder.is_dir() and not folder.is_symlink() and folder.resolve(strict=True) == folder.absolute(),
                'unsafe alternate seed directory')
        require({p.name for p in folder.iterdir()} == {DB}, 'alternate seed inventory must contain only the database template')
        seed = folder / DB
        require(seed.is_file() and not seed.is_symlink() and seed.resolve(strict=True) == seed.absolute() and seed.read_bytes() == data[DB],
                'alternate seed readback mismatch')


def write_seed_mirrors(mirrors, data):
    for folder in mirrors:
        require(folder.resolve() == folder.absolute() and not folder.is_symlink(), 'unsafe alternate seed directory')
        folder.mkdir(parents=True, exist_ok=True)
        require(not any(folder.iterdir()), 'alternate seed directory is not empty')
        with (folder / DB).open('xb') as stream:
            stream.write(data[DB])
    verify_seed_mirrors(mirrors, data)


def seed_paths(folders, mirrors, data):
    require(len(set(folders) | set(mirrors)) == len(folders) + len(mirrors), 'overlapping package and seed layouts')
    verify_seed_mirrors(mirrors, data)
    paths = [folder / DB for folder in (*folders, *mirrors)]
    require(all(p.is_file() and not p.is_symlink() and p.resolve(strict=True) == p.absolute() and p.read_bytes() == data[DB] for p in paths),
            'package seed readback mismatch')
    return paths


def layout_selftest():
    """Filesystem regressions with actual disposable files, not a native host."""
    def reject(action, expected):
        try:
            action()
        except RuntimeError as exc:
            require(expected in str(exc), 'wrong refusal: ' + str(exc))
        else:
            raise AssertionError('unsafe package layout accepted: ' + expected)

    cases = 0
    data = {DB: b'synthetic seed', DLL: b'synthetic dll'}
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp).resolve()
        for arch, index in MODULE_ROOT.items():
            host = root / arch
            host.mkdir()
            folders, databases, mirrors = native_package_layout(host, arch)
            roots = (host, host / 'profile')
            require(folders == [roots[index] / COMPONENT_DIR[arch] / 'foo_discogger'], 'wrong primary root')
            require(databases == [r / 'configuration' / DB for r in roots], 'wrong independent profile roots')
            require(mirrors == [roots[1-index] / COMPONENT_DIR[arch] / 'foo_discogger'], 'wrong alternate root')
            folders[0].mkdir(parents=True)
            for name, value in data.items():
                (folders[0] / name).write_bytes(value)
            write_seed_mirrors(mirrors, data)
            paths = seed_paths(folders, mirrors, data)
            require(len(list(host.rglob(DLL))) == 1 and len(paths) == 2, 'duplicate DLL or missing seeds')
            cases += 1
            for path in paths: path.unlink()
            require(not list(host.rglob(DB)), 'seed survived restart fixture removal')
            for path in paths:
                with path.open('xb') as stream: stream.write(data[DB])
            verify_seed_mirrors(mirrors, data)
            require(seed_paths(folders, mirrors, data) == paths, 'seed recovery changed paths')
            cases += 1
            reject(lambda: native_package_layout(host, arch), 'not fresh'); cases += 1
            reject(lambda: seed_paths(folders, folders, data), 'overlapping'); cases += 1
            (mirrors[0] / DLL).write_bytes(data[DLL])
            reject(lambda: verify_seed_mirrors(mirrors, data), 'only the database template'); cases += 1
            (mirrors[0] / DLL).unlink()
            (mirrors[0] / DB).write_bytes(b'tampered')
            reject(lambda: verify_seed_mirrors(mirrors, data), 'readback mismatch'); cases += 1
            reject(lambda: write_seed_mirrors(mirrors, data), 'not empty'); cases += 1
            (mirrors[0] / DB).unlink()
            reject(lambda: verify_seed_mirrors(mirrors, data), 'only the database template'); cases += 1
        reject(lambda: native_package_layout(root, 'wrong'), 'unknown'); cases += 1
    print(f'PASS: single-archive layout ({cases} filesystem cases; no native host claim)')
    return cases


if __name__ == '__main__':
    layout_selftest()
