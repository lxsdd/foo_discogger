"""Independent, runner-local oracle for cross-binary Tag Mapping GUI exports.

Candidate based on foo_discogger 66ed44528c55b2ffd2a7ca7918b2a9610f3078be.
The real host adapter must supply exports from distinct clean DLL executions.
This module never writes a foobar profile, starts a host, or changes media.
"""
from dataclasses import dataclass
import json
from pathlib import Path
import re
import uuid

MAX_BYTES = 8 * 1024 * 1024
MAX_ROWS = 4096
MAX_NAME = 1024
MAX_SCRIPT = 256 * 1024
FLAGS = ('write', 'update', 'freeze write', 'freeze update', 'freeze name', 'multivalue')
FIELDS = frozenset(('guid', 'name', 'script', *FLAGS))
GUID = re.compile(r'[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}')
STAGES = ('predecessor_applied', 'predecessor_restart', 'mod_first_start', 'mod_restart')


class EvidenceError(RuntimeError):
    pass


def require(ok, message):
    if not ok:
        raise EvidenceError(message)


def unique_fields(pairs):
    result = {}
    for key, value in pairs:
        require(key not in result, 'duplicate JSON field')
        result[key] = value
    return result


def validate_text(value, maximum, label, name=False):
    require(isinstance(value, str), f'invalid {label} type')
    try:
        raw = value.encode('utf-8', errors='strict')
    except UnicodeError as exc:
        raise EvidenceError(f'invalid {label} UTF-8') from exc
    require(len(raw) <= maximum and b'\0' not in raw, f'invalid {label} length/content')
    if name:
        require(bool(raw.strip(b' ')) and all(b >= 32 and b != 127 for b in raw), 'invalid tag name')
    return value


@dataclass(frozen=True)
class Row:
    guid: str
    name: str
    script: str
    flags: tuple

    def as_json(self):
        return {'guid': self.guid, 'name': self.name, 'script': self.script,
                **dict(zip(FLAGS, self.flags))}


def decode(raw):
    require(isinstance(raw, bytes) and 0 < len(raw) <= MAX_BYTES, 'invalid mapping export size')
    try:
        data = json.loads(raw.decode('utf-8-sig', errors='strict'), object_pairs_hook=unique_fields)
    except (UnicodeError, ValueError, RecursionError) as exc:
        raise EvidenceError('invalid mapping JSON') from exc
    require(isinstance(data, list) and 0 < len(data) <= MAX_ROWS, 'invalid mapping row count')
    seen = set()
    result = []
    for obj in data:
        require(isinstance(obj, dict) and set(obj) == FIELDS, 'unexpected mapping fields')
        guid = obj['guid']
        require(isinstance(guid, str) and GUID.fullmatch(guid), 'invalid mapping GUID')
        guid = str(uuid.UUID(guid))
        require(guid != str(uuid.UUID(int=0)) and guid not in seen, 'null or duplicate mapping GUID')
        seen.add(guid)
        name = validate_text(obj['name'], MAX_NAME, 'name', name=True)
        script = validate_text(obj['script'], MAX_SCRIPT, 'script')
        flags = tuple(obj[key] for key in FLAGS)
        require(all(isinstance(value, str) and value in ('0', '1') for value in flags), 'invalid mapping flag')
        result.append(Row(guid, name, script, flags))
    return tuple(result)


def encode(rows):
    data = json.dumps([row.as_json() for row in rows], ensure_ascii=False,
                      separators=(',', ':')).encode('utf-8')
    require(decode(data) == tuple(rows), 'fixture roundtrip mismatch')
    return data


# Custom entries are deliberately unfrozen: init_tag_mappings() on both
# versions clears freeze flags of custom, non-default tags. The multivalue
# flag is derived from profile policy, not independently persisted by the
# SDK serializer. Unique fixture names are outside the default list.
CUSTOM = (
    Row('2e7fb390-2a85-4664-89bb-75d69a976c9a', 'QA_UPGRADE_MIX_É', '%TRACK_TITLE% / %RELEASE_YEAR%', ('1','0','0','0','0','0')),
    Row('2e7fb390-2a85-4664-89bb-75d69a976c9b', 'QA_UPGRADE_EDITION', '%RELEASE_COUNTRY% / %RELEASE_ID%', ('0','1','0','0','0','0')),
    Row('2e7fb390-2a85-4664-89bb-75d69a976c9c', 'QA_UPGRADE_DISABLED', 'literal – Ω', ('0','0','0','0','0','0')),
    Row('2e7fb390-2a85-4664-89bb-75d69a976c9d', 'QA_UPGRADE_BOTH', '%TRACK_TITLE%', ('1','1','0','0','0','0')),
)


def expected_append(baseline):
    baseline = tuple(baseline)
    require(bool(baseline), 'empty predecessor baseline')
    require(len(baseline) + len(CUSTOM) <= MAX_ROWS, 'fixture exceeds row bound')
    ids = {row.guid for row in baseline}
    names = {row.name.casefold() for row in baseline}
    require(len(ids) == len(baseline), 'duplicate predecessor GUID')
    require(not any(row.guid in ids or row.name.casefold() in names for row in CUSTOM), 'custom fixture already present')
    return baseline + CUSTOM


def verify(stage, expected, actual):
    require(stage in STAGES, 'unknown upgrade stage')
    require(len(expected) == len(actual), f'{stage}: mapping row count changed')
    for index, (old, new) in enumerate(zip(expected, actual)):
        require(old.guid == new.guid, f'{stage}: row {index}: identity/order changed')
        require(old.name == new.name, f'{stage}: row {index}: name changed')
        require(old.script == new.script, f'{stage}: row {index}: script changed')
        for field, a, b in zip(FLAGS, old.flags, new.flags):
            require(a == b, f'{stage}: row {index}: {field} changed')


class UpgradeEvidence:
    """Strict ordered evidence, independent expected baseline and exact DLL hashes.

    Call only after native process/loaded module identity verification. Each
    observation must be a newly exported file from a reopened real dialog.
    Caller owns process isolation, GUI actions, and actual profile shutdown.
    """
    def __init__(self, baseline_bytes, predecessor_hash, mod_hash):
        require(all(isinstance(h, str) and re.fullmatch('[0-9a-f]{64}', h)
                    for h in (predecessor_hash, mod_hash)), 'invalid DLL hash')
        require(predecessor_hash != mod_hash, 'identical DLLs')
        self.expected = expected_append(decode(baseline_bytes))
        self.hashes = (predecessor_hash, predecessor_hash, mod_hash, mod_hash)
        self.count = 0

    def fixture_bytes(self):
        # Import using the real predecessor Append from ... action, never
        # overwrite the installed default list or fabricate a profile blob.
        return encode(CUSTOM)

    def observe(self, stage, dll_hash, export_bytes):
        require(self.count < len(STAGES) and stage == STAGES[self.count], 'missing/repeated/out-of-order stage')
        require(dll_hash == self.hashes[self.count], 'wrong loaded DLL identity')
        verify(stage, self.expected, decode(export_bytes))
        self.count += 1

    def complete(self):
        require(self.count == len(STAGES), 'incomplete mapping upgrade evidence')
        return True


def read_export(path, root):
    """Bounded read of a runner-owned export, not an arbitrary owner file."""
    root = Path(root).resolve(strict=True)
    path = Path(path)
    require(path.is_absolute() and path.parent.resolve(strict=True) == root and
            not path.is_symlink() and path.is_file() and path.resolve(strict=True) == path,
            'unsafe export location')
    with path.open('rb') as stream:
        data = stream.read(MAX_BYTES + 1)
    require(len(data) <= MAX_BYTES, 'oversized export')
    return data
