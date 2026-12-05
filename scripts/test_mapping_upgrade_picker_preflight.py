import importlib.util
from pathlib import Path
import tempfile
import unittest
from contextlib import redirect_stdout
from io import StringIO
from types import SimpleNamespace
from mapping_upgrade_host import NativeMappingDialog

spec=importlib.util.spec_from_file_location('preflight',Path(__file__).with_name('host-mapping-picker-preflight.py'))
preflight=importlib.util.module_from_spec(spec);spec.loader.exec_module(preflight)

class ReceiptTests(unittest.TestCase):
    def test_exact_native_receipt(self):
        p=Path('runner')/'x Ω.tm'
        preflight.verify_receipt(dict(accepted=True,error=0,path=str(p)),p)
    def test_bad_native_receipts(self):
        p=Path('runner')/'x.tm'
        base=dict(accepted=True,error=0,path=str(p))
        for bad in (dict(accepted=False),dict(error=1),dict(path='wrong.tm'),dict(accepted=1),dict(error=False),dict(extra=1)):
            with self.subTest(bad=bad),self.assertRaises(RuntimeError):preflight.verify_receipt({**base,**bad},p)
    def test_wrong_native_path_never_normalized_into_pass(self):
        p=Path('runner')/'x.tm'
        with self.assertRaises(RuntimeError):preflight.verify_receipt(dict(accepted=True,error=0,path=str(p).upper()),p)

class ExportTests(unittest.TestCase):
    def setUp(self):
        tmp=tempfile.TemporaryDirectory();self.addCleanup(tmp.cleanup)
        self.root=Path(tmp.name).resolve();self.path=self.root/'baseline.tm'
        self.d=NativeMappingDialog.__new__(NativeMappingDialog);self.d.root=self.root
        self.d.find=lambda *args:10
        self.d.package=SimpleNamespace(responsive=lambda h:True)
        def wait(test,label):
            if not test():raise RuntimeError('native mapping timeout: '+label)
        self.d.wait=wait
    def test_fresh_export(self):
        self.path.write_bytes(b'[]');self.d.await_fresh_export(10,self.path)
    def test_missing_empty_wrong_export_fails_with_inventory(self):
        for mode in ('missing','empty','wrong'):
            with self.subTest(mode=mode):
                if mode=='empty':self.path.touch()
                if mode=='wrong':(self.root/'different.tm').write_bytes(b'[]')
                out=StringIO()
                with redirect_stdout(out), self.assertRaisesRegex(RuntimeError,'fresh export'):
                    self.d.await_fresh_export(10,self.path)
                self.assertIn('DISCOGGER_MAPPING_EXPORT_MISSING',out.getvalue())
                if mode=='wrong':self.assertIn('different.tm',out.getvalue())
    def test_wrong_dialog_or_unresponsive_refuses(self):
        self.path.write_bytes(b'[]')
        for mode in ('wrong','unresponsive'):
            self.d.find=lambda *args:99 if mode=='wrong' else 10
            self.d.package.responsive=lambda h:mode!='unresponsive'
            with self.subTest(mode=mode),redirect_stdout(StringIO()),self.assertRaises(RuntimeError):self.d.await_fresh_export(10,self.path)

if __name__=='__main__':unittest.main()
