"""Exercise actual NativeMappingDialog methods at simulated UI boundaries."""
from pathlib import Path
from types import SimpleNamespace
import tempfile
import unittest
from mapping_upgrade_host import NativeMappingDialog
from mapping_upgrade_oracle import require

class DialogHarness(NativeMappingDialog):
    def __init__(self,root):
        self.root=root;self.events=[];self.dirty=False;self.fault=None;self.opened=False
        self.package=SimpleNamespace(responsive=self.responsive)
        self.u=SimpleNamespace(IsWindow=lambda h:self.opened)
    def responsive(self,h):
        self.events.append(('ready',h));return self.fault!='unresponsive'
    def find(self,titles,extras=()):return (99 if self.fault=='changed-dialog' else 10) if self.opened else None
    def wait(self,test,label,timeout=15):
        value=test();require(value,label);return value
    def open(self):
        require(not self.opened,'already opened');self.opened=True;self.events.append('open');return 10
    def activate(self,h):self.events.append(('activate',h))
    def control(self,h,cid,kind,*,enabled=True):
        self.events.append(('control',cid,enabled))
        if cid==1053:require(self.dirty==enabled,'wrong Apply state')
        return cid
    def click(self,h):
        self.events.append(('click',h));self.opened=False
        if h==2:self.dirty=False
    def menu(self,dialog,label,title):self.events.append(('menu',label,title));return 20
    def choose(self,picker,path):
        self.events.append(('choose',path.name))
        if path.name=='input.tm':self.dirty=self.fault not in ('nochange', 'duplicate')
        else:
            path.write_bytes(b'[]')
            if self.fault=='export-clears-dirty':self.dirty=False

class DialogTests(unittest.TestCase):
    def setUp(self):
        t=tempfile.TemporaryDirectory();self.addCleanup(t.cleanup);self.root=Path(t.name).resolve();self.path=self.root/'input.tm';self.path.write_bytes(b'fixture');self.d=DialogHarness(self.root)
    def test_real_append_cancel_changed_and_unchanged(self):
        for changed in (False,True):
            with self.subTest(changed=changed):
                self.d=DialogHarness(self.root);self.d.fault=None if changed else 'duplicate'
                self.assertEqual(self.d.append_and_cancel(self.path,f'out-{changed}.tm',changed=changed),b'[]')
                self.assertEqual([x for x in self.d.events if isinstance(x,tuple) and x[0]=='control' and x[1]==1053],[('control',1053,changed)]*2)
                self.assertIn(('click',2),self.d.events);self.assertNotIn(('click',1),self.d.events)
    def test_dirty_state_before_and_after_export(self):
        for fault in ('nochange','export-clears-dirty'):
            with self.subTest(fault=fault):
                self.d=DialogHarness(self.root);self.d.fault=fault
                with self.assertRaisesRegex(RuntimeError,'wrong Apply state'):self.d.append_and_cancel(self.path,fault+'.tm',changed=True)
                self.assertNotIn(('click',2),self.d.events)
    def test_wrong_dirty_state_on_duplicate(self):
        with self.assertRaisesRegex(RuntimeError,'wrong Apply state'):self.d.append_and_cancel(self.path,'dup.tm',changed=False)
        self.assertNotIn(('click',2),self.d.events)
    def test_unresponsive_or_changed_dialog(self):
        for fault in ('unresponsive','changed-dialog'):
            self.d=DialogHarness(self.root);self.d.fault=fault
            with self.subTest(fault=fault),self.assertRaises(RuntimeError):self.d.append_and_cancel(self.path,'bad.tm',changed=True)
            self.assertNotIn(('click',2),self.d.events)
    def test_original_apply_retained(self):
        self.d.append_and_apply(self.path);self.assertIn(('click',1),self.d.events)
    def test_stale_output_never_reused(self):
        (self.root/'stale.tm').write_bytes(b'old')
        with self.assertRaisesRegex(RuntimeError,'stale mapping export'):self.d.append_and_cancel(self.path,'stale.tm',changed=True)
        self.assertEqual((self.root/'stale.tm').read_bytes(),b'old');self.assertNotIn(('click',2),self.d.events)
    def test_actual_control_disabled_fence(self):
        d=NativeMappingDialog.__new__(NativeMappingDialog);d.owned=lambda h:h in (10,1053);d.cls=lambda h:'Button'
        d.u=SimpleNamespace(GetDlgItem=lambda h,cid:cid,IsWindowVisible=lambda h:True,IsWindowEnabled=lambda h:False)
        self.assertEqual(d.control(10,1053,'Button',enabled=False),1053)
        with self.assertRaisesRegex(RuntimeError,'wrong native control state'):d.control(10,1053,'Button')

if __name__=='__main__':unittest.main()
