"""Exact filename selection for the runner's classic and Shell common dialogs."""
import ctypes as c
from ctypes import wintypes as w
from dataclasses import dataclass, replace
import os
import time
from mapping_upgrade_oracle import require
from mapping_upgrade_picker_input import NativePickerInput, click_exact, type_exact

TITLES = ('Save to file...', 'Append from file...')
MAPPING_TITLES = ('Tag Mapping', 'Tag Mapping (PWT)')


@dataclass(frozen=True)
class Field:
    hwnd: int
    cid: int
    ancestry: tuple  # immediate parent first, excluding the verified picker
    usable: bool
    ancestors: tuple = ()  # native handles; empty in classic layout
    ancestor_ids: tuple = ()


@dataclass(frozen=True)
class Target:
    edit: int
    button: int
    layout: str
    ancestors: tuple = ()
    ancestor_ids: tuple = ()


def field_layout(f):
    chain = tuple(x.casefold() for x in f.ancestry)
    if any('search' in x for x in chain):
        return None
    if f.cid == 0x480 and not chain:
        return 'classic'
    if (f.cid == 1001 and chain[:1] == ('combobox',)
            and 'directuihwnd' in chain and 'duiviewwndclassname' in chain
            and not any('search' in x for x in chain)):
        return 'shell'
    # cmb13 (dlgs.h, 0x47c) is the documented Explorer filename combo.
    # Its Edit child may have a different ID than the modern Shell edit.
    if chain[:1] == ('combobox',) and len(f.ancestor_ids) == len(chain):
        if f.ancestor_ids[0] == 0x47c or (chain[:2] == ('combobox', 'comboboxex32')
                and f.ancestor_ids[1] == 0x47c):
            return 'filename-combo'
    return None


def resolve_field(fields):
    candidates = [(f, field_layout(f)) for f in fields if field_layout(f)]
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
        self.last_target = None
        self.entered_path = None
        self.entry_attempted = False
        self.field_diagnostics = []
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

    def live_child(self, h):
        return bool(h and self.u.IsWindow(h) and self.u.IsChild(self.picker, h))

    def child_class(self, h):
        # Inspect only class metadata, not content. EnumChildWindows is not a
        # frozen snapshot; unrelated Shell/autocomplete windows can disappear
        # or belong to another process. Never send input to those windows.
        if not self.live_child(h):
            return None
        buf = c.create_unicode_buffer(256)
        n = self.u.GetClassNameW(h, buf, len(buf))
        if not self.live_child(h):
            return None
        require(0 < n < len(buf) - 1, 'file picker child class unavailable')
        return buf.value

    def field(self, h):
        d, u, p = self.d, self.u, self.picker
        if (self.child_class(h) or '').casefold() != 'edit':
            return None
        cid = u.GetDlgCtrlID(h)
        chain, ancestors, ancestor_ids = [], [], []
        parent = u.GetParent(h)
        while parent != p:
            require(len(chain) < 16 and parent not in ancestors, 'unsafe filename edit ancestry')
            kind = self.child_class(parent)
            if kind is None:
                return None  # disappeared/reparented before selection
            chain.append(kind)
            ancestors.append(parent)
            ancestor_ids.append(u.GetDlgCtrlID(parent))
            parent = u.GetParent(parent)
        f = Field(h, cid, tuple(chain), False, tuple(ancestors), tuple(ancestor_ids))
        if len(self.field_diagnostics) < 32:
            self.field_diagnostics.append((cid, tuple(zip(chain, ancestor_ids)), bool(d.owned(h))))
        if not field_layout(f):
            return None  # unrelated edit, including search/autocomplete
        # Ownership is mandatory for every matching filename candidate and
        # all its ancestors, even if a second valid candidate also exists.
        require(all(self.live_child(a) and d.owned(a) for a in (h, *ancestors)),
                'foreign or changed native filename candidate')
        c.set_last_error(0)
        style = u.GetWindowLongW(h, -16)
        require(style != 0 or not c.get_last_error(), 'filename edit style unavailable')
        usable = u.IsWindowVisible(h) and u.IsWindowEnabled(h) and not style & 0x0820
        return Field(h, cid, tuple(chain), bool(usable), tuple(ancestors), tuple(ancestor_ids))

    def fields(self):
        u, p = self.u, self.picker
        self.field_diagnostics = []
        handles = []
        @self.callback
        def visit(h, _):
            handles.append(h)
            return len(handles) <= 256
        u.EnumChildWindows(p, visit, 0)
        require(len(handles) <= 256, 'file picker control inventory exceeds bound')
        require(len(set(handles)) == len(handles), 'duplicate file picker descendant')
        # Collect HWNDs quickly, then resolve only current filename candidates.
        # The selected candidate is re-resolved at every action boundary.
        return [f for h in handles if (f := self.field(h)) is not None]

    def initial_fields(self):
        # A visible top-level HWND can precede its filename child controls.
        # Wait only before any action, never on ambiguity or an ownership error.
        # Let Shell finish creating and positioning the child windows.
        self.identity()
        time.sleep(1.0)
        def ready():
            self.identity()
            fields = self.fields()
            require(len(fields) <= 1, 'missing or ambiguous native filename edit')
            return fields if fields and fields[0].usable else None
        return self.d.wait(ready, 'initial native filename control', 5)

    @staticmethod
    def same_field_identity(first, current):
        return current is not None and replace(current, usable=first.usable) == first

    def pre_entry_ready(self, selected, button):
        # The selected edit may become temporarily unavailable between
        # inventory and revalidation. Only its readiness may vary.
        current = self.field(selected.hwnd)
        require(self.same_field_identity(selected, current), 'filename edit identity changed')
        if selected.usable and current.usable:
            return

        def ready():
            self.identity()
            fields = self.fields()
            require(len(fields) == 1, 'missing or ambiguous native filename edit')
            require(self.same_field_identity(selected, fields[0]), 'filename edit identity changed')
            require(self.d.control(self.picker, 1, 'Button') == button, 'file picker button changed')
            self.identity()
            current = self.field(selected.hwnd)
            require(self.same_field_identity(selected, current), 'filename edit identity changed')
            return fields[0].usable and current.usable

        self.d.wait(ready, 'native filename snapshot readiness', 3)

    def snapshot(self):
        self.identity()
        try:
            fields = self.initial_fields() if self.last_target is None else self.fields()
            before_entry = self.entered_path is None
            if before_entry:
                # A subsequent pre-entry snapshot may observe the same
                # candidate while it is disabled, hidden or read-only.
                require(len(fields) == 1, 'missing or ambiguous native filename edit')
                selected = fields[0]
                edit, layout = selected.hwnd, field_layout(selected)
                require(edit and layout, 'invalid native filename edit')
            else:
                edit, layout = resolve_field(fields)
                selected = next(f for f in fields if f.hwnd == edit)
            button = self.d.control(self.picker, 1, 'Button')
            self.identity()
            target = Target(edit, button, layout, selected.ancestors, selected.ancestor_ids)
            if before_entry:
                require(self.last_target is None or self.last_target == target,
                        'file picker target changed before text entry')
                self.pre_entry_ready(selected, button)
            else:
                require(self.field(edit) == selected, 'filename edit changed')
            self.last_target = target
            return self.last_target
        except RuntimeError:
            print('DISCOGGER_PICKER_FIELDS title=' + repr(self.title) +
                  ' edit_inventory=' + repr(self.field_diagnostics), flush=True)
            raise

    def check_edit(self, edit, *, require_ready=True):
        self.identity()
        f = self.field(edit)
        target = self.last_target
        require(target is not None and edit == target.edit and f is not None
                and field_layout(f) == target.layout and f.ancestors == target.ancestors
                and f.ancestor_ids == target.ancestor_ids
                and self.d.owned(edit), 'unsafe filename edit action')
        if require_ready:
            require(f.usable, 'unsafe filename edit action')
        return f.usable

    def wait_edit_ready(self, edit):
        # Focusing the Shell edit may briefly disable/make it read-only.
        # Poll only readiness of the SAME owned target before Unicode input;
        # identity/owner/ancestry/foreground failures still escape immediately.
        # No text/input operation is retried; confirmation reads stay strict.
        return self.d.wait(lambda: self.check_edit(edit, require_ready=False),
                           'native filename edit readiness', 3)

    def enter_path(self, edit, path):
        # The first readback after SendInput is observational, not another
        # input action. Shell controls can temporarily lose readiness while
        # processing the already submitted Unicode input. Pin the complete
        # field identity before entry and wait only on that same candidate.
        selected = self.field(edit)
        self.check_edit(edit, require_ready=False)
        require(selected is not None, 'filename edit identity changed')
        target = self.last_target
        type_exact(NativePickerInput(self), edit, path, lambda: self.wait_edit_ready(edit))

        def settled():
            self.identity()
            fields = self.fields()
            require(len(fields) == 1, 'missing or ambiguous native filename edit')
            current = fields[0]
            require(self.same_field_identity(selected, current), 'filename edit identity changed')
            require(self.last_target == target and
                    self.d.control(self.picker, 1, 'Button') == target.button,
                    'file picker target changed during initial readback')
            self.identity()
            live = self.field(edit)
            require(self.same_field_identity(selected, live), 'filename edit identity changed')
            if not (current.usable and live.usable):
                return False
            # read() still applies the existing strict action fence. Any
            # identity error or new readiness race there remains terminal.
            return self.read(edit) == path

        self.d.wait(settled, 'native filename text entry', 5)

    def write(self, edit, path):
        # Snapshot readiness is not a reservation: the same Shell edit can
        # become unavailable before write() begins. Wait before ANY input,
        # preserving exact identity/uniqueness and without replaying actions.
        require(self.entered_path is None, 'native picker text already entered')
        require(not self.entry_attempted, 'native picker text entry already attempted')
        target = self.last_target
        require(target is not None and edit == target.edit, 'unsafe filename edit action')
        def ready():
            self.identity()
            fields = self.fields()
            require(len(fields) == 1, 'missing or ambiguous native filename edit')
            field = fields[0]
            current = Target(field.hwnd, self.d.control(self.picker, 1, 'Button'),
                             field_layout(field), field.ancestors, field.ancestor_ids)
            require(current == target, 'file picker target changed before text entry')
            usable = self.check_edit(edit, require_ready=False)
            return field.usable and usable
        self.d.wait(ready, 'native filename pre-write readiness', 3)
        # Even a failed or partial SendInput attempt cannot be replayed.
        self.entry_attempted = True
        self.enter_path(edit, path)
        self.entered_path = path

    def read(self, edit):
        self.check_edit(edit)
        out, result = c.create_unicode_buffer(1024), c.c_size_t()
        require(self.u.SendMessageTimeoutW(edit, 0x000D, len(out), c.addressof(out), 2, 3000, c.byref(result)), 'cannot read native picker path')
        return out.value

    def click_confirm(self, button, guard):
        click_exact(NativePickerInput(self), button, guard)

    def confirm(self, button):
        previous = self.last_target
        require(previous is not None and previous.button == button and self.entered_path is not None,
                'missing file picker confirmation receipt')
        def guard():
            require(self.snapshot() == previous, 'file picker confirmation changed')
            require(self.read(previous.edit) == self.entered_path, 'native picker path changed before confirmation')
            require(self.snapshot() == previous, 'file picker confirmation changed')
        self.click_confirm(button, guard)

    def wait_closed(self):
        self.d.wait(lambda: not self.u.IsWindow(self.picker), 'file picker closed')
