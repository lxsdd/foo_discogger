"""Fail-closed readiness for the pinned disposable foobar2000 package host.

An enabled, responsive main window is necessary but not sufficient. In
particular, the predecessor can show an additional Information dialog.
Unknown dialogs are never acknowledged or closed by this helper.
"""
import ctypes
from ctypes import wintypes as w
import os
import re
import time


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def is_main_title(title):
    # The pinned player is not playing or loading user media in this test.
    return re.fullmatch(r"foobar2000(?: v[0-9]+(?:\.[0-9]+){1,3})?", title,
                        flags=re.IGNORECASE) is not None


def describe_native_window(pid, hwnd, title):
    """Best-effort, bounded, read-only diagnostic; no edits or button clicks."""
    prefix = f"title={title[:160]!r}"
    if os.name != 'nt' or os.environ.get('GITHUB_ACTIONS') != 'true':
        return prefix + ' body=unavailable outside isolated Windows runner'
    try:
        u = ctypes.WinDLL('user32', use_last_error=True)
        callback = ctypes.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
        u.GetWindowThreadProcessId.argtypes = [w.HWND, ctypes.POINTER(w.DWORD)]
        u.GetWindowThreadProcessId.restype = w.DWORD
        u.IsWindowVisible.argtypes = [w.HWND]
        u.IsWindowVisible.restype = w.BOOL
        u.GetClassNameW.argtypes = [w.HWND, w.LPWSTR, ctypes.c_int]
        u.GetClassNameW.restype = ctypes.c_int
        u.EnumChildWindows.argtypes = [w.HWND, callback, w.LPARAM]
        u.EnumChildWindows.restype = w.BOOL
        u.SendMessageTimeoutW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM,
                                          w.UINT, w.UINT, ctypes.POINTER(ctypes.c_size_t)]
        u.SendMessageTimeoutW.restype = w.LPARAM

        def owned_visible(h):
            owner = w.DWORD()
            return bool(u.GetWindowThreadProcessId(h, ctypes.byref(owner))) and owner.value == pid and bool(u.IsWindowVisible(h))

        def cls(h):
            buf = ctypes.create_unicode_buffer(128)
            return buf.value if u.GetClassNameW(h, buf, len(buf)) else ''

        if not owned_visible(hwnd):
            return prefix + ' body=window disappeared or ownership changed'
        kind = cls(hwnd)
        labels = []
        visited = reads = 0

        @callback
        def collect(h, _):
            nonlocal visited, reads
            visited += 1
            if visited > 64 or reads >= 4:
                return False
            # Only visible static text of this process. No edit fields or
            # arbitrary control data; at most 4 bounded reads.
            if not owned_visible(h) or cls(h).casefold() != 'static':
                return True
            reads += 1
            buf = ctypes.create_unicode_buffer(513)
            count = ctypes.c_size_t()
            if u.SendMessageTimeoutW(h, 0x000D, len(buf), ctypes.addressof(buf),
                                     2, 200, ctypes.byref(count)) and buf.value:
                labels.append(buf.value[:512])
            return True

        u.EnumChildWindows(hwnd, collect, 0)
        if not owned_visible(hwnd):
            return prefix + ' body=window disappeared during observation'
        return f'{prefix} class={kind!r} static_text={labels!r}'
    except Exception as exc:
        return prefix + f' body=unavailable ({type(exc).__name__})'


def wait_for_ready(proc, databases, expect_error, *, windows, close_window,
                   responsive, observed_database, describe=describe_native_window,
                   timeout=50, allow_setup=True):
    deadline = time.monotonic() + timeout
    ready_since = None
    ready_window = None
    installed = None
    saw_error = False
    appearance_pending = False
    unknown = []
    reported = set()
    while time.monotonic() < deadline:
        require(proc.poll() is None, 'native host exited during startup')
        visible = windows(proc.pid)
        require(not any('foobar2000 has crashed' in title.lower() for _, title in visible), 'native host crash dialog')
        errors = [h for h, title in visible if title == 'foo_discogger initialization']
        appearance = [h for h, title in visible if title == 'Quick Appearance Setup']
        main = [h for h, title in visible if is_main_title(title)]
        unknown = [(h, title) for h, title in visible if h not in errors and h not in appearance and h not in main]
        require(len(errors) <= 1, 'ambiguous initialization dialog')
        require(len(appearance) <= 1, 'ambiguous appearance setup dialog')
        require(len(main) <= 1, 'ambiguous native main window')
        require(not errors or expect_error, 'unexpected Discogger initialization error')
        require(not appearance or allow_setup, 'unexpected late appearance setup')
        current = observed_database(databases)
        if installed is not None:
            require(current == installed, 'profile database location changed during startup')
        installed = current
        appearance_pending = bool(appearance)
        if unknown:
            # Never close an unknown window, including a generic Information
            # dialog. A transient window may disappear of its own accord.
            for h, title in unknown:
                key = (h, title)
                if key not in reported and len(reported) < 4:
                    reported.add(key)
                    print('DISCOGGER_STARTUP_UNKNOWN_WINDOW ' + describe(proc.pid, h, title), flush=True)
            ready_since = ready_window = None
        elif errors:
            if not saw_error:
                close_window(errors[0])
                saw_error = True
            ready_since = ready_window = None
        elif appearance:
            close_window(appearance[0])
            ready_since = ready_window = None
        elif installed is not None and saw_error == expect_error and len(main) == 1 and responsive(main[0]):
            now = time.monotonic()
            if ready_since is None or ready_window != main[0]:
                ready_since, ready_window = now, main[0]
            elif now - ready_since >= 2:
                return installed
        else:
            ready_since = ready_window = None
        time.sleep(0.25)
    if unknown:
        raise RuntimeError('unexpected native startup modal: ' + repr([title for _, title in unknown]))
    raise RuntimeError('appearance setup still blocks native host' if appearance_pending else 'expected native startup state not observed')


def startup_guard_selftest():
    """Deterministic original readiness-loop regression, no Windows claim."""
    from unittest.mock import patch

    main = (10, 'foobar2000 v2.26.1')
    info = (11, 'Information')
    setup = (12, 'Quick Appearance Setup')
    error = (13, 'foo_discogger initialization')
    cases = 0

    def scenario(view, *, expected=None, minimum=2, enabled=lambda _: True,
                 allow_setup=True, expect_error=False, expected_closed=(), expected_reports=()):
        nonlocal cases
        now = 0.0
        closed, reports = [], []

        class Proc:
            pid = 123
            def poll(self): return None

        def sleep(seconds):
            nonlocal now
            now += seconds

        def describe(pid, hwnd, title):
            require(pid == 123, 'foreign diagnostic PID')
            reports.append((hwnd, title))
            return repr(title)

        def close(hwnd):
            require(hwnd in (setup[0], error[0]), 'unknown window was closed')
            if hwnd not in closed:
                closed.append(hwnd)

        with patch.object(time, 'monotonic', lambda: now), patch.object(time, 'sleep', sleep):
            try:
                result = wait_for_ready(Proc(), ['db'], expect_error, windows=lambda pid: view(now),
                                        close_window=close, responsive=lambda hwnd: enabled(now),
                                        observed_database=lambda _: 'db', describe=describe,
                                        timeout=10, allow_setup=allow_setup)
            except RuntimeError as exc:
                require(str(exc) == expected, 'wrong refusal: ' + str(exc))
            else:
                require(expected is None and result == 'db' and now >= minimum, 'false readiness success')
        require(closed == list(expected_closed), 'unexpected automatic dismissal')
        require(reports == list(expected_reports), 'missing or repeated diagnostic')
        cases += 1

    scenario(lambda t: [main])
    scenario(lambda t: [main, info], expected="unexpected native startup modal: ['Information']", expected_reports=(info,))
    scenario(lambda t: [main, info] if t < 4 else [main], minimum=6, expected_reports=(info,))
    scenario(lambda t: [main, info] if 1 <= t < 4 else [main], minimum=6, expected_reports=(info,))
    scenario(lambda t: [main, info, setup], expected="unexpected native startup modal: ['Information']", expected_reports=(info,))
    scenario(lambda t: [main, setup] if t < 1 else [main], minimum=3, expected_closed=(setup[0],))
    scenario(lambda t: [main, setup], allow_setup=False, expected='unexpected late appearance setup')
    scenario(lambda t: [main, error] if t < 1 else [main], expect_error=True, minimum=3, expected_closed=(error[0],))
    scenario(lambda t: [main, (14, 'foobar2000 has crashed')], expected='native host crash dialog')
    scenario(lambda t: [main, (14, 'foobar2000 warning')], expected="unexpected native startup modal: ['foobar2000 warning']", expected_reports=((14, 'foobar2000 warning'),))
    scenario(lambda t: [main, (14, '<untitled dialog>')], expected="unexpected native startup modal: ['<untitled dialog>']", expected_reports=((14, '<untitled dialog>'),))
    scenario(lambda t: [main, (14, main[1])], expected='ambiguous native main window')
    scenario(lambda t: [main], enabled=lambda t: t >= 3, minimum=5)
    scenario(lambda t: [main], enabled=lambda t: False, expected='expected native startup state not observed')
    scenario(lambda t: [main] if t < 1 else [(15, main[1])], minimum=3)
    print(f'PASS: strict native startup readiness ({cases} unknown-modal/identity/late-setup cases)')
    return cases


if __name__ == '__main__':
    startup_guard_selftest()
