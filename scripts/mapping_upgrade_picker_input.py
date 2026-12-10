"""Runner-only user-equivalent input for the exact native filename control."""
import ctypes as c
from ctypes import wintypes as w
import os
from mapping_upgrade_oracle import require
from mapping_upgrade_popup import GuiThreadInfo, MouseInput


class KeyInput(c.Structure):
    _fields_ = [('wVk', w.WORD), ('wScan', w.WORD), ('dwFlags', w.DWORD),
                ('time', w.DWORD), ('dwExtraInfo', c.c_size_t)]


class InputUnion(c.Union):
    _fields_ = [('mi', MouseInput), ('ki', KeyInput)]


class Input(c.Structure):
    _anonymous_ = ('data',)
    _fields_ = [('type', w.DWORD), ('data', InputUnion)]


def unicode_units(path):
    require(isinstance(path, str) and 0 < len(path) < 259 and '\0' not in path,
            'invalid picker input text')
    raw = path.encode('utf-16-le', errors='strict')
    require(len(raw) < 518, 'picker path exceeds UTF-16 bound')
    return tuple(int.from_bytes(raw[i:i+2], 'little') for i in range(0, len(raw), 2))


def keyboard_events(path):
    units = unicode_units(path)
    events = (Input * (len(units) * 2))()
    for i, unit in enumerate(units):
        events[2*i].type = events[2*i+1].type = 1  # INPUT_KEYBOARD
        events[2*i].ki.wScan = events[2*i+1].ki.wScan = unit
        events[2*i].ki.dwFlags, events[2*i+1].ki.dwFlags = 4, 6  # UNICODE, KEYUP
    return events


def click_exact(api, hwnd, guard):
    guard()
    point = api.point(hwnd)
    api.move(point)
    guard()
    require(api.point(hwnd, expected_point=point) == point and api.cursor() == point, 'picker click target changed')
    api.mouse_click()


def type_exact(api, hwnd, path, guard):
    events = keyboard_events(path)
    click_exact(api, hwnd, guard)
    api.wait_focus(hwnd)
    guard()
    api.select_all(hwnd)
    guard()
    require(api.focused(hwnd) and api.selected_all(hwnd), 'picker filename focus or selection changed')
    api.send(events)


class NativePickerInput:
    def __init__(self, picker):
        require(os.name == 'nt' and os.environ.get('GITHUB_ACTIONS') == 'true', 'native picker input runner only')
        self.p, self.d, self.u = picker, picker.d, picker.u
        for name, args, restype in (
            ('GetGUIThreadInfo', [w.DWORD, c.POINTER(GuiThreadInfo)], w.BOOL),
            ('GetWindowRect', [w.HWND, c.POINTER(w.RECT)], w.BOOL),
            ('WindowFromPoint', [w.POINT], w.HWND),
            ('SetCursorPos', [c.c_int, c.c_int], w.BOOL),
            ('GetCursorPos', [c.POINTER(w.POINT)], w.BOOL),
            ('SendInput', [w.UINT, c.POINTER(Input), c.c_int], w.UINT),
        ):
            self.d._bind(name, args, restype)
        require(c.sizeof(Input) == (40 if c.sizeof(c.c_void_p) == 8 else 28), 'incorrect native picker INPUT ABI')

    def point(self, hwnd, *, expected_point=None):
        target = self.p.last_target
        if target is not None and hwnd == target.edit:
            # The edit may briefly become unavailable after a successful
            # readiness guard. Wait only on the already identified HWND;
            # do not replay clicks or accept a different target.
            return self.d.wait(lambda: self._point(hwnd, filename=True, expected_point=expected_point),
                               'native filename click readiness', 3)
        return self._point(hwnd, filename=False, expected_point=expected_point)

    def _point(self, hwnd, *, filename, expected_point=None):
        self.p.identity()
        require(self.d.owned(hwnd) and self.p.live_child(hwnd), 'unsafe picker input target identity')
        if filename and not self.p.check_edit(hwnd, require_ready=False):
            return None
        ready = self.u.IsWindowVisible(hwnd) and self.u.IsWindowEnabled(hwnd)
        if filename and not ready:
            return None
        require(ready, 'unsafe picker input target readiness')
        bounds, rect = w.RECT(), w.RECT()
        require(self.u.GetWindowRect(self.p.picker, c.byref(bounds)) and self.u.GetWindowRect(hwnd, c.byref(rect)),
                'picker input bounds unavailable')
        require(bounds.left <= rect.left < rect.right <= bounds.right and bounds.top <= rect.top < rect.bottom <= bounds.bottom,
                'picker input target outside dialog')
        x, y = (rect.left + rect.right)//2, (rect.top + rect.bottom)//2
        require(expected_point is None or (x, y) == expected_point, 'picker click target changed')
        hit = self.u.WindowFromPoint(w.POINT(x,y))
        # The initial hit-test must succeed immediately. Only after the
        # exact first hit and cursor move may the pinned filename point be
        # temporarily obscured. Poll observations, not input; geometry
        # changes, identity failures and confirmation mismatches stay fatal.
        if filename and expected_point is not None and hit != hwnd:
            return None
        require(hit == hwnd, 'picker input hit-test mismatch')
        return x, y

    def move(self, point):
        self.p.identity()
        require(self.u.SetCursorPos(*point), 'picker cursor move failed')

    def cursor(self):
        point = w.POINT()
        require(self.u.GetCursorPos(c.byref(point)), 'picker cursor readback failed')
        return point.x, point.y

    def send(self, events):
        self.p.identity()
        require(self.u.SendInput(len(events), events, c.sizeof(Input)) == len(events), 'picker input incomplete')

    def mouse_click(self):
        events = (Input * 2)()
        events[0].mi.dwFlags, events[1].mi.dwFlags = 2, 4
        self.send(events)

    def focused(self, hwnd):
        self.p.identity()
        require(self.d.owned(hwnd) and self.p.live_child(hwnd), 'foreign picker focus target')
        pid = w.DWORD()
        tid = self.u.GetWindowThreadProcessId(hwnd, c.byref(pid))
        require(tid and pid.value == self.d.proc.pid, 'picker focus thread mismatch')
        info = GuiThreadInfo(); info.cbSize = c.sizeof(info)
        require(self.u.GetGUIThreadInfo(tid, c.byref(info)), 'picker focus unavailable')
        return info.hwndFocus == hwnd and info.hwndActive == self.p.picker and not info.flags & 0x1e

    def wait_focus(self, hwnd):
        self.d.wait(lambda: self.focused(hwnd), 'native filename focus', 3)

    def select_all(self, hwnd):
        require(self.focused(hwnd), 'native filename focus lost')
        result = c.c_size_t()
        require(self.u.SendMessageTimeoutW(hwnd, 0x00B1, 0, -1, 2, 3000, c.byref(result)), 'filename selection failed')  # EM_SETSEL

    def selected_all(self, hwnd):
        if not self.focused(hwnd): return False
        text = self.p.read(hwnd)
        n = len(text.encode('utf-16-le')) // 2
        require(n < 0xffff, 'filename selection exceeds bound')
        result = c.c_size_t()
        require(self.u.SendMessageTimeoutW(hwnd, 0x00B0, 0, 0, 2, 3000, c.byref(result)), 'filename selection readback failed')  # EM_GETSEL
        return result.value == n << 16
