"""Read runner evidence using one Windows handle metadata contract.

Python path stat and descriptor fstat need not expose the same Windows
metadata (including timestamp and file-ID representations). Do not compare
them. Open the actual file without following its final reparse point; deny
concurrent write/delete sharing while obtaining the bytes and two stamps.
"""
import ctypes as c
from ctypes import wintypes as w
from mapping_upgrade_oracle import require


class FileId(c.Structure):
    _fields_ = [('volume', c.c_uint64), ('identifier', c.c_ubyte * 16)]


class FileBasic(c.Structure):
    _fields_ = [('creation', c.c_int64), ('access', c.c_int64),
                ('write', c.c_int64), ('change', c.c_int64), ('attributes', c.c_uint32)]


class FileStandard(c.Structure):
    _fields_ = [('allocation', c.c_int64), ('size', c.c_int64), ('links', c.c_uint32),
                ('delete_pending', c.c_ubyte), ('directory', c.c_ubyte)]


def native_stamp(identity, basic, standard):
    identifier = bytes(identity.identifier)
    require(any(identifier) and standard.links == 1 and not standard.delete_pending
            and not standard.directory and not basic.attributes & 0x410,
            'unsafe evidence file identity')  # DIRECTORY | REPARSE_POINT
    return (identity.volume, identifier, basic.attributes, standard.links,
            standard.size, basic.write, basic.change)


def read_windows(path, max_bytes, allow_empty, validate_path):
    require((c.sizeof(FileId), c.sizeof(FileBasic), c.sizeof(FileStandard)) == (24, 40, 24),
            'unsupported Windows evidence metadata ABI')
    k = c.WinDLL('kernel32', use_last_error=True)
    for name, args, restype in (
        ('CreateFileW', [w.LPCWSTR, w.DWORD, w.DWORD, c.c_void_p, w.DWORD, w.DWORD, w.HANDLE], w.HANDLE),
        ('GetFileType', [w.HANDLE], w.DWORD),
        ('GetFileInformationByHandleEx', [w.HANDLE, c.c_int, c.c_void_p, w.DWORD], w.BOOL),
        ('ReadFile', [w.HANDLE, c.c_void_p, w.DWORD, c.POINTER(w.DWORD), c.c_void_p], w.BOOL),
        ('CloseHandle', [w.HANDLE], w.BOOL),
    ):
        fn = getattr(k, name); fn.argtypes = args; fn.restype = restype
    handle = k.CreateFileW(str(path), 0x80000000, 1, None, 3, 0x00200000, None)
    if handle in (None, c.c_void_p(-1).value):
        raise c.WinError(c.get_last_error())
    try:
        require(k.GetFileType(handle) == 1, 'unsafe evidence file type')
        def query(kind, value):
            if not k.GetFileInformationByHandleEx(handle, kind, c.byref(value), c.sizeof(value)):
                raise c.WinError(c.get_last_error())
            return value
        def stamp():
            return native_stamp(query(18, FileId()), query(0, FileBasic()), query(1, FileStandard()))
        before = stamp()
        require((allow_empty or before[4] > 0) and 0 <= before[4] <= max_bytes,
                'invalid evidence file size')
        validate_path()
        # Read one extra byte to refuse growth, but never allocate unbounded data.
        buf = c.create_string_buffer(before[4] + 1)
        count = w.DWORD()
        if not k.ReadFile(handle, buf, len(buf), c.byref(count), None):
            raise c.WinError(c.get_last_error())
        require(count.value == before[4] and stamp() == before, 'evidence changed during read')
        validate_path()
        return buf.raw[:count.value], before
    finally:
        if not k.CloseHandle(handle):
            raise c.WinError(c.get_last_error())
