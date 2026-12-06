"""Runner-only receipt ledger for mapping migration evidence.

Empty files are permitted only on explicit predecessor probe receipts when
the pinned Jansson FD capability is absent; the caller classifies them as
unavailable, not successful JSON exports. All other receipts must be nonempty.
"""
import hashlib
import os
from pathlib import Path
import re
import stat
from mapping_upgrade_oracle import MAX_BYTES, EvidenceError, require

LEGACY_PROBES = frozenset(('baseline.tm','predecessor_applied.tm','predecessor_restart.tm'))


def _file_stamp(info):
    # The disposable CI profile uses regular, single-link local files. A
    # reparse point or an unavailable file identity is not evidence.
    require(stat.S_ISREG(info.st_mode) and info.st_nlink == 1 and info.st_ino != 0 and
            not (getattr(info, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT),
            'unsafe evidence file identity')
    return (info.st_dev, info.st_ino, stat.S_IFMT(info.st_mode), info.st_nlink,
            info.st_size, info.st_mtime_ns, info.st_ctime_ns)


def read_snapshot(path, root, *, allow_empty=False):
    """One bounded, stable snapshot of an owned runner evidence file.

    This is not a security sandbox against a privileged concurrent writer.
    The isolated runner owns the directory; reject observed substitution,
    hardlinks, reparse points, partial reads and size/metadata changes.
    """
    root, path = Path(root), Path(path)
    try:
        def validate_path():
            require(root.is_absolute() and root.resolve(strict=True) == root and
                    path.is_absolute() and path.parent == root and
                    path.resolve(strict=True) == path, 'unsafe export location')
        validate_path()
        if os.name == 'nt':
            from mapping_upgrade_evidence_windows import read_windows
            return read_windows(path, MAX_BYTES, allow_empty, validate_path)
        before = _file_stamp(path.lstat())
        require((allow_empty or before[4] > 0) and before[4] <= MAX_BYTES, 'invalid evidence file size')
        flags = os.O_RDONLY | getattr(os, 'O_BINARY', 0) | getattr(os, 'O_NOFOLLOW', 0) | getattr(os, 'O_NONBLOCK', 0)
        with os.fdopen(os.open(path, flags), 'rb') as stream:
            require(_file_stamp(os.fstat(stream.fileno())) == before, 'evidence changed before read')
            data = stream.read(MAX_BYTES + 1)
            require(len(data) == before[4] and _file_stamp(os.fstat(stream.fileno())) == before,
                    'evidence changed during read')
        require(_file_stamp(path.lstat()) == before and path.resolve(strict=True) == path and
                root.resolve(strict=True) == root, 'evidence changed after read')
        return data, before
    except OSError as exc:
        raise EvidenceError('missing or unreadable evidence file') from exc


class EvidenceFiles:
    """Bind every GUI receipt to a fresh actual file until final shutdown."""
    def __init__(self, root):
        self.root = Path(root).resolve(strict=True)
        self.records = {}
        require(self.root.is_dir(), 'unsafe evidence root')

    def fresh(self, name):
        require(isinstance(name, str) and re.fullmatch(r'[a-z0-9][a-z0-9_-]*\.tm', name) and
                name not in self.records, 'invalid or repeated evidence name')
        require(self.root.resolve(strict=True)==self.root and self.root.is_dir(), 'unsafe evidence root')
        path = self.root / name
        try:
            path.lstat()
        except FileNotFoundError:
            return path
        raise EvidenceError('stale mapping evidence')

    def record(self, name, reported, *, allow_empty=False):
        require(isinstance(name, str) and re.fullmatch(r'[a-z0-9][a-z0-9_-]*\.tm', name) and
                name not in self.records, 'invalid or repeated evidence name')
        require(type(allow_empty) is bool and (not allow_empty or name in LEGACY_PROBES), 'empty evidence policy refused')
        actual, stamp = read_snapshot(self.root / name, self.root, allow_empty=allow_empty)
        require(isinstance(reported, bytes) and actual == reported, 'reported evidence differs from file')
        self.records[name] = (hashlib.sha256(actual).digest(), stamp, allow_empty)
        return actual

    def create(self, name, data):
        require(isinstance(data,bytes) and 0 < len(data) <= MAX_BYTES, 'invalid evidence fixture size')
        path = self.fresh(name)
        with path.open('xb') as stream:
            stream.write(data)
        self.record(name, data)
        return path

    def check_all(self):
        for name, (digest, expected_stamp, allow_empty) in self.records.items():
            actual, stamp = read_snapshot(self.root / name, self.root, allow_empty=allow_empty)
            require(stamp == expected_stamp and hashlib.sha256(actual).digest() == digest,
                    'recorded mapping evidence changed: ' + name)
