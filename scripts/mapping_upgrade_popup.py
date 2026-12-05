"""Runner-only native mapping popup selection; never guess menu positions.

Use the existing TrackPopupMenu handler and documented Win32 menu queries.
No external process can steal focus between opening and selecting the menu.
"""
import ctypes as c
from ctypes import wintypes as w
from dataclasses import dataclass
import os
import time
from mapping_upgrade_oracle import require

LABELS = ('Restore defaults', 'Other defaults...', 'Export...', 'Import...', 'Append from ...')
COMMANDS = {'Export...': 3, 'Append from ...': 5}


@dataclass(frozen=True)
class MenuSnapshot:
    hwnd: int
    menu: int
    labels: tuple
    command: int
    enabled: bool
    index: int
    point: tuple


def validate(snapshot, label):
    require(label in COMMANDS, 'unsupported mapping menu action')
    require(snapshot is not None and snapshot.hwnd and snapshot.menu, 'mapping popup unavailable')
    require(snapshot.labels == LABELS, 'unexpected mapping popup inventory')
    require(snapshot.index == LABELS.index(label) and snapshot.command == COMMANDS[label], 'mapping popup command mismatch')
    require(snapshot.enabled, 'mapping popup command disabled or not a leaf')
    require(len(snapshot.point) == 2, 'invalid menu hit point')
    return snapshot


def select_popup(api, label):
    """One original menu open and one verified selection, no fallback clicks."""
    require(label in COMMANDS, 'unsupported mapping menu action')
    api.open()
    first = validate(api.wait_snapshot(label), label)
    api.move(first.point)
    # The cursor move can change the active popup. Re-read all identity,
    # inventory, command, bounds and hit-test evidence before sending input.
    second = validate(api.snapshot(label), label)
    require(second == first and api.cursor() == first.point, 'mapping popup changed before selection')
    api.click(second)


class GuiThreadInfo(c.Structure):
    _fields_ = [('cbSize', w.DWORD), ('flags', w.DWORD), ('hwndActive', w.HWND),
                ('hwndFocus', w.HWND), ('hwndCapture', w.HWND), ('hwndMenuOwner', w.HWND),
                ('hwndMoveSize', w.HWND), ('hwndCaret', w.HWND), ('rcCaret', w.RECT)]


class MenuBarInfo(c.Structure):
    _fields_ = [('cbSize', w.DWORD), ('rcBar', w.RECT), ('hMenu', w.HMENU),
                ('hwndMenu', w.HWND), ('focusFlags', w.DWORD)]


class MouseInput(c.Structure):
    _fields_ = [('dx', w.LONG), ('dy', w.LONG), ('mouseData', w.DWORD),
                ('dwFlags', w.DWORD), ('time', w.DWORD), ('dwExtraInfo', c.c_size_t)]


class Input(c.Structure):
    # The mouse member is the largest member of the native INPUT union.
    _fields_ = [('type', w.DWORD), ('mi', MouseInput)]


class NativeMappingPopup:
    def __init__(self, dialog, owner, button):
        require(os.name == 'nt' and os.environ.get('GITHUB_ACTIONS') == 'true', 'native popup runner only')
        self.d, self.owner, self.button, self.u = dialog, owner, button, dialog.u
        self.callback = c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
        bindings = (
            ('GetGUIThreadInfo', [w.DWORD, c.POINTER(GuiThreadInfo)], w.BOOL),
            ('EnumThreadWindows', [w.DWORD, self.callback, w.LPARAM], w.BOOL),
            ('GetMenuBarInfo', [w.HWND, w.LONG, w.LONG, c.POINTER(MenuBarInfo)], w.BOOL),
            ('GetMenuItemCount', [w.HMENU], c.c_int),
            ('GetMenuStringW', [w.HMENU, w.UINT, w.LPWSTR, c.c_int, w.UINT], c.c_int),
            ('GetMenuItemID', [w.HMENU, c.c_int], w.UINT),
            ('GetMenuState', [w.HMENU, w.UINT, w.UINT], w.UINT),
            ('GetSubMenu', [w.HMENU, c.c_int], w.HMENU),
            ('GetMenuItemRect', [w.HWND, w.HMENU, w.UINT, c.POINTER(w.RECT)], w.BOOL),
            ('MenuItemFromPoint', [w.HWND, w.HMENU, w.POINT], c.c_int),
            ('WindowFromPoint', [w.POINT], w.HWND),
            ('GetWindowRect', [w.HWND, c.POINTER(w.RECT)], w.BOOL),
            ('SetCursorPos', [c.c_int, c.c_int], w.BOOL),
            ('GetCursorPos', [c.POINTER(w.POINT)], w.BOOL),
            ('SendInput', [w.UINT, c.POINTER(Input), c.c_int], w.UINT),
        )
        for name, args, restype in bindings:
            dialog._bind(name, args, restype)
        require(c.sizeof(Input) == (40 if c.sizeof(c.c_void_p) == 8 else 28), 'incorrect native INPUT ABI')
        self.last = 'not opened'

    def thread(self):
        require(self.d.proc.poll() is None and self.d.owned(self.owner), 'mapping popup owner exited')
        require(self.d.owned(self.u.GetForegroundWindow()), 'foreign foreground during mapping popup')
        pid = w.DWORD()
        thread = self.u.GetWindowThreadProcessId(self.owner, c.byref(pid))
        require(thread and pid.value == self.d.proc.pid, 'foreign mapping owner thread')
        return thread

    def open(self):
        self.d.activate(self.owner)
        require(self.d.control(self.owner, 1019, 'Button') == self.button, 'mapping button changed')
        thread = self.thread()
        info = GuiThreadInfo(); info.cbSize = c.sizeof(info)
        require(self.u.GetGUIThreadInfo(thread, c.byref(info)) and not info.flags & 0x14 and not info.hwndMenuOwner, 'stale native popup')
        # Same BN_CLICKED notification as the resource's ordinary push button.
        # The real handler calls TrackPopupMenu(TPM_RETURNCMD).
        require(self.u.PostMessageW(self.owner, 0x0111, 1019, self.button), 'mapping menu dispatch failed')

    def snapshot(self, label):
        thread = self.thread()
        info = GuiThreadInfo(); info.cbSize = c.sizeof(info)
        require(self.u.GetGUIThreadInfo(thread, c.byref(info)), 'mapping menu thread unavailable')
        self.last = f'flags={info.flags:#x} owner={info.hwndMenuOwner!r}'
        if not info.flags & 0x14 or not info.hwndMenuOwner:
            return None
        require(info.hwndMenuOwner == self.owner, 'foreign native popup owner')
        popups = []
        @self.callback
        def collect(h, _):
            if self.d.owned(h) and self.u.IsWindowVisible(h) and self.d.cls(h) == '#32768':
                popups.append(h)
            return True
        require(self.u.EnumThreadWindows(thread, collect, 0), 'native popup enumeration failed')
        require(len(popups) <= 1, 'ambiguous native popup windows')
        if not popups:
            self.last += ' no visible menu window'
            return None
        hwnd = popups[0]
        mbi = MenuBarInfo(); mbi.cbSize = c.sizeof(mbi)
        # OBJID_CLIENT identifies the actual popup, not the owner's menu bar.
        if not self.u.GetMenuBarInfo(hwnd, -4, 0, c.byref(mbi)) or not mbi.hMenu:
            self.last += ' GetMenuBarInfo unavailable'
            return None
        menu = mbi.hMenu
        count = self.u.GetMenuItemCount(menu)
        require(count == len(LABELS), 'unexpected mapping popup item count')
        names = []
        for index in range(count):
            buf = c.create_unicode_buffer(256)
            require(0 < self.u.GetMenuStringW(menu, index, buf, len(buf), 0x400) < len(buf)-1, 'native popup label unavailable')
            names.append(buf.value)
        require(tuple(names) == LABELS, 'unexpected mapping popup inventory: ' + repr(names))
        index = names.index(label)
        command = self.u.GetMenuItemID(menu, index)
        state = self.u.GetMenuState(menu, index, 0x400)  # MF_BYPOSITION
        enabled = state != 0xffffffff and not state & 0x803 and not self.u.GetSubMenu(menu, index)
        rect, bounds = w.RECT(), w.RECT()
        require(self.u.GetMenuItemRect(None, menu, index, c.byref(rect)) and self.u.GetWindowRect(hwnd, c.byref(bounds)), 'native popup bounds unavailable')
        require(bounds.left <= rect.left < rect.right <= bounds.right and bounds.top <= rect.top < rect.bottom <= bounds.bottom, 'unsafe native popup bounds')
        x, y = (rect.left + rect.right)//2, (rect.top + rect.bottom)//2
        point = w.POINT(x, y)
        require(self.u.WindowFromPoint(point) == hwnd and self.u.MenuItemFromPoint(None, menu, point) == index, 'native menu hit-test mismatch')
        return MenuSnapshot(hwnd, menu, tuple(names), command, bool(enabled), index, (x, y))

    def wait_snapshot(self, label):
        try:
            return self.d.wait(lambda: self.snapshot(label), 'original mapping popup', 8)
        except RuntimeError as exc:
            raise RuntimeError(f'{exc}; {self.last}') from exc

    def move(self, point):
        self.thread()
        require(self.u.SetCursorPos(*point), 'native popup cursor move failed')

    def cursor(self):
        point = w.POINT()
        require(self.u.GetCursorPos(c.byref(point)), 'native popup cursor unavailable')
        return point.x, point.y

    def click(self, snapshot):
        label = snapshot.labels[snapshot.index]
        require(self.snapshot(label) == snapshot and self.cursor() == snapshot.point, 'native popup changed at click boundary')
        # Only the isolated runner desktop, after all real hit-tests. A single
        # SendInput call inserts the down/up pair without a guessed keystroke.
        events = (Input * 2)()
        events[0].mi.dwFlags = 0x0002
        events[1].mi.dwFlags = 0x0004
        require(self.u.SendInput(2, events, c.sizeof(Input)) == 2, 'native popup selection input incomplete')
        print(f'DISCOGGER_MAPPING_POPUP_SELECTED label={label!r} command={snapshot.command}', flush=True)
