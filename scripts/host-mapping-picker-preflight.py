"""Early native common-dialog receipt gate, with no Discogger DLL or owner data.

The disposable worker calls the original OPENFILENAME flags and returns the
actual Windows API result. The controller drives the same adapter as the real
upgrade. No fallback path, profile injection, extra dependencies or artifacts.
"""
import ctypes as c
from ctypes import wintypes as w
import importlib.util
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from mapping_upgrade_host import NativeMappingDialog
from mapping_upgrade_oracle import require

TITLES = ('Save to file...', 'Append from file...')


class OpenFilename(c.Structure):
    _fields_ = [('lStructSize', w.DWORD), ('hwndOwner', w.HWND), ('hInstance', w.HINSTANCE),
        ('lpstrFilter', w.LPCWSTR), ('lpstrCustomFilter', w.LPWSTR), ('nMaxCustFilter', w.DWORD),
        ('nFilterIndex', w.DWORD), ('lpstrFile', w.LPWSTR), ('nMaxFile', w.DWORD),
        ('lpstrFileTitle', w.LPWSTR), ('nMaxFileTitle', w.DWORD), ('lpstrInitialDir', w.LPCWSTR),
        ('lpstrTitle', w.LPCWSTR), ('Flags', w.DWORD), ('nFileOffset', w.WORD),
        ('nFileExtension', w.WORD), ('lpstrDefExt', w.LPCWSTR), ('lCustData', w.LPARAM),
        ('lpfnHook', c.c_void_p), ('lpTemplateName', w.LPCWSTR), ('pvReserved', c.c_void_p),
        ('dwReserved', w.DWORD), ('FlagsEx', w.DWORD)]


def runner_root():
    require(os.name == 'nt' and os.environ.get('GITHUB_ACTIONS') == 'true', 'native picker preflight runner only')
    require(not any(os.environ.get(k) for k in ('DISCOGS_OAUTH_CONSUMER_KEY','DISCOGS_OAUTH_CONSUMER_SECRET',
        'DISCOGS_OAUTH_ACCESS_TOKEN','DISCOGS_OAUTH_TOKEN_SECRET','DISCOGGER_QA_MEDIA_DIR')), 'unexpected preflight credentials or media')
    return Path(os.environ['RUNNER_TEMP']).resolve(strict=True)


def worker(root, title):
    require(root.resolve(strict=True) == root and root.is_relative_to(runner_root()) and title in TITLES,
            'invalid picker preflight worker arguments')
    receipt = root / 'receipt.json'
    require(not receipt.exists() and not receipt.is_symlink(), 'stale picker receipt')
    u = c.WinDLL('user32', use_last_error=True)
    k = c.WinDLL('kernel32', use_last_error=True)
    dlg = c.WinDLL('comdlg32', use_last_error=True)
    callback = c.WINFUNCTYPE(w.LPARAM, w.HWND, w.UINT, w.WPARAM, w.LPARAM)
    @callback
    def proc(hwnd, msg, wp, lp):
        return 0
    k.GetModuleHandleW.argtypes = [w.LPCWSTR]; k.GetModuleHandleW.restype = w.HMODULE
    u.CreateDialogIndirectParamW.argtypes = [w.HINSTANCE, c.c_void_p, w.HWND, callback, w.LPARAM]
    u.CreateDialogIndirectParamW.restype = w.HWND
    u.ShowWindow.argtypes = [w.HWND,w.INT]; u.ShowWindow.restype = w.BOOL
    u.SetForegroundWindow.argtypes = [w.HWND]; u.SetForegroundWindow.restype = w.BOOL
    u.DestroyWindow.argtypes = [w.HWND]; u.DestroyWindow.restype = w.BOOL
    template = c.create_string_buffer(struct.pack('<IIHhhhh',0x90c80080,0,0,20,20,240,100) + b'\0\0\0\0' + 'Tag Mapping\0'.encode('utf-16-le'))
    hwnd = u.CreateDialogIndirectParamW(k.GetModuleHandleW(None),c.addressof(template),None,proc,0)
    require(hwnd, 'preflight owner creation failed')
    try:
        u.ShowWindow(hwnd,5); u.SetForegroundWindow(hwnd)
        save = title == TITLES[0]
        # Exactly the relevant predecessor OPENFILENAME settings. No hook,
        # no forced legacy/Explorer flag, no alternate filesystem location.
        text = c.create_unicode_buffer(260)
        filters = c.create_unicode_buffer('Tag Mapping Files (*.tm)\0*.tm\0All Files (*.*)\0*.*\0\0')
        ofn = OpenFilename(); ofn.lStructSize = c.sizeof(ofn)
        require(ofn.lStructSize == (152 if c.sizeof(c.c_void_p)==8 else 88), 'incorrect OPENFILENAME ABI')
        ofn.hwndOwner = hwnd
        ofn.lpstrFilter = c.cast(filters,w.LPCWSTR)
        ofn.lpstrFile = c.cast(text,w.LPWSTR)
        ofn.nMaxFile = 260 if save else 259
        ofn.lpstrTitle = title
        ofn.lpstrDefExt = 'tm' if save else None
        ofn.Flags = 0x02000000 | (0 if save else 0x1000)
        fn = dlg.GetSaveFileNameW if save else dlg.GetOpenFileNameW
        fn.argtypes = [c.POINTER(OpenFilename)]; fn.restype = w.BOOL
        dlg.CommDlgExtendedError.restype = w.DWORD
        accepted = bool(fn(c.byref(ofn)))
        error = 0 if accepted else dlg.CommDlgExtendedError()
        with receipt.open('x',encoding='utf-8') as stream:
            json.dump({'accepted':accepted,'error':error,'path':text.value},stream,ensure_ascii=True)
    finally:
        u.DestroyWindow(hwnd)


def verify_receipt(value,path):
    require(isinstance(value,dict) and set(value) == {'accepted','error','path'}, 'invalid native picker receipt')
    require(value['accepted'] is True and type(value['error']) is int and value['error']==0, 'native file dialog did not accept the selection')
    require(value['path'] == str(path), 'native API returned a different filename')


def package_module():
    spec = importlib.util.spec_from_file_location('picker_preflight_package',Path(__file__).with_name('host-discogger-package.py'))
    module = importlib.util.module_from_spec(spec); spec.loader.exec_module(module)
    return module


def run_picker(root, title, path):
    proc = subprocess.Popen([sys.executable,str(Path(__file__).resolve()),'--worker',str(root),title],cwd=root)
    try:
        adapter = NativeMappingDialog.__new__(NativeMappingDialog)
        adapter.package, adapter.proc, adapter.root = package_module(),proc,root
        adapter.bind_window_api()
        owner = adapter.wait(lambda: adapter.find(('Tag Mapping',),(title,)), 'preflight owner',15)
        picker = adapter.wait(lambda: adapter.find((title,),('Tag Mapping',)), 'preflight picker',15)
        require(adapter.cls(owner)=='#32770' and adapter.cls(picker)=='#32770' and adapter.u.GetWindow(picker,4)==owner,
                'preflight picker owner/class mismatch')
        adapter.pending_picker=(picker,owner,title)
        adapter.choose(picker,path)
        require(proc.wait(timeout=10)==0, 'native picker worker failed')
        receipt=root/'receipt.json'
        require(receipt.is_file() and not receipt.is_symlink() and receipt.stat().st_size <= 4096, 'native picker receipt missing or oversized')
        value=json.loads(receipt.read_text(encoding='utf-8'))
        verify_receipt(value,path)
        receipt.unlink()
        print('DISCOGGER_NATIVE_PICKER_API_RECEIPT=PASS title='+repr(title),flush=True)
    finally:
        if proc.poll() is None:
            proc.kill();proc.wait(timeout=10)


def main():
    with tempfile.TemporaryDirectory(prefix='discogger-picker-preflight-',dir=runner_root()) as temp:
        root=Path(temp).resolve(strict=True);path=root/'mapping name Ω.tm'
        run_picker(root,TITLES[0],path)
        require(not path.exists(), 'preflight save unexpectedly wrote a file')
        with path.open('xb') as stream:stream.write(b'[]')
        run_picker(root,TITLES[1],path)
        require(path.read_bytes()==b'[]', 'preflight open changed input file')
    print('DISCOGGER_NATIVE_PICKER_PREFLIGHT=PASS',flush=True)


if __name__ == '__main__':
    if len(sys.argv)==4 and sys.argv[1]=='--worker': worker(Path(sys.argv[2]),sys.argv[3])
    else:
        require(len(sys.argv)==1,'invalid preflight arguments')
        main()
