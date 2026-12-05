"""Runner-only original two-binary tag mapping qualification adapter.

No profile blob injection, owner media, network or QA-only DLL commands.
The host boundary is injectable solely to test orchestration on non-Windows.
"""
import ctypes
from ctypes import wintypes as w
import os
from pathlib import Path
import subprocess
import stat
import time
import wave
from mapping_upgrade_oracle import STAGES, UpgradeEvidence, read_export, require
from mapping_upgrade_popup import NativeMappingPopup, select_popup
from mapping_upgrade_picker import NativeFilePicker, submit_path


class MappingUpgradeHost:
    def __init__(self, package, root, old_hash, new_hash, *, dialog_factory=None):
        self.package = package
        self.root = Path(root).resolve(strict=True)
        self.hashes = (old_hash, old_hash, new_hash, new_hash)
        self.evidence = None
        self.count = 0
        self.failed = False
        self.inspected = False
        self.dialog_factory = dialog_factory or NativeMappingDialog

    def inspect(self, exe, proc, dll_hash):
        require(not self.failed and not self.inspected and self.count < len(STAGES) and dll_hash == self.hashes[self.count], 'unexpected native mapping host stage/hash')
        stage = STAGES[self.count]
        dialog = self.dialog_factory(self.package, self.root, exe, proc)
        if self.count == 0:
            baseline = dialog.export_fresh('baseline.tm')
            self.evidence = UpgradeEvidence(baseline, self.hashes[0], self.hashes[2])
            fixture = self.root / 'append-input.tm'
            with fixture.open('xb') as f:
                f.write(self.evidence.fixture_bytes())
            dialog.append_and_apply(fixture)
        observed = dialog.export_fresh(stage + '.tm')
        self.evidence.observe(stage, dll_hash, observed)
        self.inspected = True

    def __call__(self, exe, folders, databases, expected_dll):
        # Reuse the same source/package/profile identity and shutdown boundary
        # as host-discogger-package.py, with a new in-process callback.
        if self.failed or self.count >= len(STAGES) or expected_dll != self.hashes[self.count]:
            self.failed = True
            require(False, 'unexpected native mapping host stage/hash')
        self.inspected = False
        try:
            result = self.package.start_and_check(exe, folders, databases, expected_dll,
                inspect=lambda proc: self.inspect(exe, proc, expected_dll))
            require(self.inspected, 'missing mapping inspection callback')
        except BaseException:
            self.failed = True
            raise
        print('DISCOGGER_MAPPING_UPGRADE_STAGE=' + STAGES[self.count] + ' PASS', flush=True)
        self.count += 1
        return result

    def complete(self):
        require(not self.failed and self.evidence is not None and self.count == len(STAGES), 'native mapping sequence incomplete')
        return self.evidence.complete()


class NativeMappingDialog:
    """Strict UI adapter: every action targets the disposable foobar PID.

    Popup selection uses the real Win32 menu inventory and hit-tests.
    Native Win32 common-dialog controls are used only after exact title, class,
    owner and PID checks. Unknown or inaccessible UI is a qualification failure.
    """
    def __init__(self, package, root, exe, proc):
        require(os.name == 'nt' and os.environ.get('GITHUB_ACTIONS') == 'true', 'native runner only')
        self.package, self.root, self.exe, self.proc = package, root, exe, proc
        runner = Path(os.environ['RUNNER_TEMP']).resolve(strict=True)
        require(root.is_relative_to(runner) and exe.resolve(strict=True).is_relative_to(runner), 'host outside runner temp')
        self.bind_window_api()
        self.pending_picker = None
        self.wav = root / 'mapping-context.wav'
        if not self.wav.exists():
            with self.wav.open('xb') as stream, wave.open(stream, 'wb') as f:
                f.setnchannels(1); f.setsampwidth(2); f.setframerate(8000); f.writeframes(b'\0' * 16000)
        require(self.wav.is_file() and not self.wav.is_symlink() and self.wav.resolve(strict=True) == self.wav, 'unsafe context fixture')

    def bind_window_api(self):
        self.u = ctypes.WinDLL('user32', use_last_error=True)
        self._bind('GetWindowThreadProcessId', [w.HWND, ctypes.POINTER(w.DWORD)], w.DWORD)
        self._bind('GetDlgItem', [w.HWND, ctypes.c_int], w.HWND)
        self._bind('GetWindow', [w.HWND, w.UINT], w.HWND)
        self._bind('GetClassNameW', [w.HWND, w.LPWSTR, ctypes.c_int], ctypes.c_int)
        self._bind('IsWindow', [w.HWND], w.BOOL)
        self._bind('IsWindowVisible', [w.HWND], w.BOOL)
        self._bind('IsWindowEnabled', [w.HWND], w.BOOL)
        self._bind('GetForegroundWindow', [], w.HWND)
        self._bind('SetForegroundWindow', [w.HWND], w.BOOL)
        self._bind('PostMessageW', [w.HWND, w.UINT, w.WPARAM, w.LPARAM], w.BOOL)
        self._bind('SendMessageTimeoutW', [w.HWND, w.UINT, w.WPARAM, w.LPARAM, w.UINT, w.UINT, ctypes.POINTER(ctypes.c_size_t)], w.LPARAM)

    def _bind(self, name, args, restype):
        fn = getattr(self.u, name); fn.argtypes = args; fn.restype = restype

    def owned(self, h):
        if not h or not self.u.IsWindow(h): return False
        pid = w.DWORD()
        return bool(self.u.GetWindowThreadProcessId(h, ctypes.byref(pid))) and pid.value == self.proc.pid

    def cls(self, h):
        require(self.owned(h), 'foreign native window')
        buf = ctypes.create_unicode_buffer(256)
        require(self.u.GetClassNameW(h, buf, len(buf)) > 0, 'cannot read native window class')
        return buf.value

    def visible(self):
        require(self.proc.poll() is None, 'native host exited')
        windows = self.package.windows(self.proc.pid)
        require(all(self.owned(h) for h, _ in windows), 'foreign window in native enumeration')
        return windows

    def wait(self, test, label, timeout=15):
        until = time.monotonic() + timeout
        while time.monotonic() < until:
            value = test()
            if value: return value
            time.sleep(.1)
        raise RuntimeError('native mapping timeout: ' + label)

    def find(self, titles, allowed_extra=()):
        windows = self.visible()
        matches = [h for h,t in windows if t in titles]
        require(len(matches) <= 1, 'ambiguous native mapping dialog')
        # Main title varies with playback; no other named host windows allowed.
        require(all(t in titles or t in allowed_extra or
                    ('foobar2000' in t.lower() and self.cls(h) != '#32770')
                    for h,t in windows), 'unexpected native mapping modal: ' + repr([t for _,t in windows]))
        return matches[0] if matches else None

    def control(self, parent, cid, kind):
        require(self.owned(parent), 'foreign control parent')
        h = self.u.GetDlgItem(parent, cid)
        require(self.owned(h) and self.cls(h).casefold() == kind.casefold(), 'missing or wrong native control: ' + str(cid))
        require(self.u.IsWindowVisible(h) and self.u.IsWindowEnabled(h), 'unavailable native control: ' + str(cid))
        return h

    def click(self, h):
        require(self.owned(h) and self.u.IsWindowVisible(h) and self.u.IsWindowEnabled(h), 'unsafe native click')
        require(self.u.PostMessageW(h, 0x00F5, 0, 0), 'native button click failed')  # BM_CLICK

    def activate(self, h):
        require(self.owned(h), 'foreign native activation')
        self.u.SetForegroundWindow(h)
        self.wait(lambda: self.u.GetForegroundWindow() == h, 'dialog foreground', 3)

    def open(self):
        require(not self.find(('Tag Mapping', 'Tag Mapping (PWT)')), 'stale tag mapping dialog')
        # Same original context command used by existing native GUI smoke.
        for route in ('Tagging/Discogger/Edit tag mappings...', 'Discogger/Edit tag mappings...', 'Edit tag mappings...'):
            subprocess.run([str(self.exe), '/context_command:' + route, str(self.wav)], cwd=self.exe.parent, check=True, timeout=15)
            try:
                h = self.wait(lambda: self.find(('Tag Mapping','Tag Mapping (PWT)')), 'Tag Mapping', 5)
            except RuntimeError as e:
                if str(e) != 'native mapping timeout: Tag Mapping': raise
                continue
            require(self.cls(h) == '#32770', 'wrong native mapping dialog class')
            self.control(h, 1019, 'Button')  # IDC_SPLIT_BTN_TAG_FILE_DEF
            self.activate(h)
            return h
        raise RuntimeError('original Edit tag mappings context route unavailable')

    def menu(self, dialog, label, picker_title):
        require(self.pending_picker is None, 'stale file picker receipt')
        button = self.control(dialog, 1019, 'Button')
        select_popup(NativeMappingPopup(self, dialog, button), label)
        picker = self.wait(lambda: self.find((picker_title,), ('Tag Mapping','Tag Mapping (PWT)')), picker_title)
        require(self.cls(picker) == '#32770' and self.u.GetWindow(picker, 4) == dialog, 'wrong file picker owner/class') # GW_OWNER
        self.pending_picker = (picker, dialog, picker_title)
        return picker

    def choose(self, picker, path):
        require(self.pending_picker is not None and self.pending_picker[0] == picker, 'missing file picker receipt')
        _, dialog, title = self.pending_picker
        require(path.parent == self.root and path.resolve() == path and len(str(path)) < 259
                and path.suffix == '.tm' and not path.is_symlink(), 'unsafe native picker path')
        require((title == 'Save to file...' and not path.exists()) or
                (title == 'Append from file...' and path.is_file()), 'file picker path/action mismatch')
        layout = submit_path(NativeFilePicker(self, picker, dialog, title), str(path))
        self.pending_picker = None
        print(f'DISCOGGER_MAPPING_PICKER_SELECTED layout={layout} title={title!r}', flush=True)

    def close(self, dialog, apply=False):
        self.activate(dialog)
        self.click(self.control(dialog, 1 if apply else 2, 'Button'))
        self.wait(lambda: not self.u.IsWindow(dialog), 'mapping dialog closed')
        require(not self.find(('Tag Mapping','Tag Mapping (PWT)')), 'mapping dialog reopened unexpectedly')

    def append_and_apply(self, path):
        require(path.is_file() and path.resolve(strict=True) == path, 'missing append fixture')
        dialog = self.open()
        picker = self.menu(dialog, 'Append from ...', 'Append from file...')
        self.choose(picker, path)
        require(self.find(('Tag Mapping','Tag Mapping (PWT)')) == dialog, 'append dialog identity changed')
        self.control(dialog, 1053, 'Button') # Apply must be enabled after append.
        self.close(dialog, apply=True)

    def await_fresh_export(self, dialog, path):
        def ready():
            require(self.find(('Tag Mapping','Tag Mapping (PWT)')) == dialog, 'export dialog identity changed')
            if not self.package.responsive(dialog):
                return False
            try:
                info = path.lstat()
            except FileNotFoundError:
                return False
            require(stat.S_ISREG(info.st_mode) and not path.is_symlink() and path.resolve(strict=True) == path,
                    'unsafe native mapping export')
            return info.st_size > 0
        try:
            self.wait(ready, 'fresh export')
        except RuntimeError:
            # Never scan the host profile or other directories. Only report
            # metadata of the already isolated synthetic mapping directory.
            entries = []
            with os.scandir(self.root) as items:
                for item in items:
                    if len(entries) >= 32:
                        break
                    info = item.stat(follow_symlinks=False)
                    entries.append((item.name[:96], info.st_size, stat.S_IFMT(info.st_mode)))
            print('DISCOGGER_MAPPING_EXPORT_MISSING expected=' + repr(path.name) +
                  ' inventory=' + repr(entries), flush=True)
            raise

    def export_fresh(self, name):
        require(Path(name).name == name and name.endswith('.tm'), 'invalid export name')
        path = self.root / name
        require(not path.exists() and not path.is_symlink(), 'stale mapping export')
        dialog = self.open()
        picker = self.menu(dialog, 'Export...', 'Save to file...')
        self.choose(picker, path)
        self.await_fresh_export(dialog, path)
        require(self.find(('Tag Mapping','Tag Mapping (PWT)')) == dialog, 'export dialog identity changed')
        self.close(dialog)
        return read_export(path, self.root)
