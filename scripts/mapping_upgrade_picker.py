"""Exact filename selection for the runner's classic and Shell common dialogs."""
import ctypes as c
from ctypes import wintypes as w
from dataclasses import dataclass
import os
from mapping_upgrade_oracle import require

TITLES = ('Save to file...', 'Append from file...')
MAPPING_TITLES = ('Tag Mapping', 'Tag Mapping (PWT)')


@dataclass(frozen=True)
class Field:
    hwnd: int
    cid: int
    ancestry: tuple  # immediate parent first, excluding the verified picker
    usable: bool


@dataclass(frozen=True)
class Target:
    edit: int
    button: int
    layout: str


def resolve_field(fields):
    candidates = []
    for f in fields:
        chain = tuple(x.casefold() for x in f.ancestry)
        if f.cid == 0x480 and not chain:
            candidates.append((f, 'classic'))
        elif (f.cid == 1001 and chain[:1] == ('combobox',)
              and 'directuihwnd' in chain and 'duiviewwndclassname' in chain
              and not any('search' in x for x in chain)):
            candidates.append((f, 'shell'))
    require(len(candidates) == 1, 'missing or ambiguous native filename edit')
    field, layout = candidates[0]
    require(field.hwnd and field.usable, 'native filename edit unavailable')
    return field.hwnd, layout


def submit_path(api, path):
    api.activate()
    first = api.snapshot()
    require(api.snapshot() == first, 'file picker target changed before text entry')
    api.write(first.edit, path)
    require(api.snapshot() == first, 'file picker target changed after text entry')
    require(api.read(first.edit) == path, 'native picker path readback mismatch')
    require(api.snapshot() == first, 'file picker target changed before confirmation')
    api.confirm(first.button)
    api.wait_closed()
    return first.layout


class NativeFilePicker:
    def __init__(self, dialog, picker, owner, title):
        require(os.name == 'nt' and os.environ.get('GITHUB_ACTIONS') == 'true', 'native picker runner only')
        require(title in TITLES, 'unsupported mapping file picker')
        self.d, self.u, self.picker, self.owner, self.title = dialog, dialog.u, picker, owner, title
        self.callback = c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
        for name, args, restype in (
            ('EnumChildWindows', [w.HWND, self.callback, w.LPARAM], w.BOOL),
            ('GetDlgCtrlID', [w.HWND], c.c_int),
            ('GetParent', [w.HWND], w.HWND),
            ('IsChild', [w.HWND, w.HWND], w.BOOL),
            ('GetWindowLongW', [w.HWND, c.c_int], w.LONG),
        ):
            dialog._bind(name, args, restype)

    def activate(self):
        self.identity(foreground=False)
        self.d.activate(self.picker)

    def identity(self, *, foreground=True):
        d, u, p = self.d, self.u, self.picker
        require(d.find((self.title,), MAPPING_TITLES) == p and d.owned(p)
                and d.cls(p) == '#32770' and d.owned(self.owner)
                and u.GetWindow(p, 4) == self.owner, 'file picker identity changed')
        require(d.find(MAPPING_TITLES, (self.title,)) == self.owner, 'file picker owner changed')
        require(u.IsWindowVisible(p) and u.IsWindowEnabled(p), 'file picker unavailable')
        if foreground:
            require(u.GetForegroundWindow() == p, 'file picker lost foreground')

    def fields(self):
        d, u, p = self.d, self.u, self.picker
        fields, failures = [], []
        visited = 0
        @self.callback
        def visit(h, _):
            nonlocal visited
            try:
                visited += 1
                require(visited <= 256, 'file picker control inventory exceeds bound')
                require(d.owned(h) and u.IsChild(p, h), 'foreign file picker descendant')
                if d.cls(h).casefold() != 'edit':
                    return True
                cid = u.GetDlgCtrlID(h)
                if cid not in (0x480, 1001):
                    return True
                chain = []
                parent = u.GetParent(h)
                while parent != p:
                    require(len(chain) < 16 and d.owned(parent) and u.IsChild(p, parent), 'unsafe filename edit ancestry')
                    chain.append(d.cls(parent))
                    parent = u.GetParent(parent)
                c.set_last_error(0)
                style = u.GetWindowLongW(h, -16)
                require(style != 0 or not c.get_last_error(), 'filename edit style unavailable')
                usable = u.IsWindowVisible(h) and u.IsWindowEnabled(h) and not style & 0x0820
                fields.append(Field(h, cid, tuple(chain), bool(usable)))
                return True
            except Exception as exc:
                failures.append(exc)
                return False
        u.EnumChildWindows(p, visit, 0)
        if failures:
            raise failures[0]
        return fields

    def snapshot(self):
        self.identity()
        edit, layout = resolve_field(self.fields())
        button = self.d.control(self.picker, 1, 'Button')
        self.identity()
        require(self.d.owned(edit) and self.u.IsChild(self.picker, edit), 'filename edit changed')
        return Target(edit, button, layout)

    def write(self, edit, path):
        text, result = c.create_unicode_buffer(path), c.c_size_t()
        require(self.u.SendMessageTimeoutW(edit, 0x000C, 0, c.addressof(text), 2, 3000, c.byref(result))
                and result.value, 'cannot set native picker path')

    def read(self, edit):
        out, result = c.create_unicode_buffer(1024), c.c_size_t()
        require(self.u.SendMessageTimeoutW(edit, 0x000D, len(out), c.addressof(out), 2, 3000, c.byref(result)), 'cannot read native picker path')
        return out.value

    def confirm(self, button):
        self.identity()
        require(self.d.control(self.picker, 1, 'Button') == button, 'file picker confirmation changed')
        self.d.click(button)

    def wait_closed(self):
        self.d.wait(lambda: not self.u.IsWindow(self.picker), 'file picker closed')
