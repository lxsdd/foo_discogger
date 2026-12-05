import unittest
from dataclasses import replace
from mapping_upgrade_picker import Field, Target, resolve_field, submit_path

CLASSIC = Field(12, 0x480, (), True)
SHELL = Field(14, 1001, ('ComboBox','FloatNotifySink','DirectUIHWND','DUIViewWndClassName'), True)
SEARCH = Field(16, 1001, ('ComboBox','SearchEditBoxWrapperClass','DirectUIHWND','DUIViewWndClassName'), True)


class FakePicker:
    def __init__(self, change_at=0, wrong_read=False, fail_close=False):
        self.calls = []
        self.target = Target(14, 1, 'shell')
        self.change_at, self.wrong_read, self.fail_close = change_at, wrong_read, fail_close
        self.snapshots = 0
    def activate(self): self.calls.append('activate')
    def snapshot(self):
        self.snapshots += 1
        self.calls.append('snapshot')
        return replace(self.target, edit=99) if self.snapshots == self.change_at else self.target
    def write(self, edit, path): self.calls.append(('write',edit)); self.path=path
    def read(self, edit):
        self.calls.append(('read',edit))
        return 'wrong.tm' if self.wrong_read else self.path
    def confirm(self, button): self.calls.append(('confirm',button))
    def wait_closed(self):
        self.calls.append('closed')
        if self.fail_close: raise RuntimeError('picker did not close')


class FilenameTests(unittest.TestCase):
    def test_classic(self): self.assertEqual(resolve_field([CLASSIC,SEARCH]),(12,'classic'))
    def test_shell(self): self.assertEqual(resolve_field([SHELL,SEARCH]),(14,'shell'))
    def test_search_only(self):
        with self.assertRaises(RuntimeError): resolve_field([SEARCH])
    def test_missing_and_ambiguous(self):
        for fields in ([],[CLASSIC,SHELL],[SHELL,replace(SHELL,hwnd=20)]):
            with self.subTest(fields=fields), self.assertRaises(RuntimeError): resolve_field(fields)
    def test_wrong_ancestry(self):
        for ancestry in ((),('Edit','DirectUIHWND','DUIViewWndClassName'),('ComboBox','DirectUIHWND'),('ComboBox','DUIViewWndClassName')):
            with self.subTest(ancestry=ancestry), self.assertRaises(RuntimeError): resolve_field([replace(SHELL,ancestry=ancestry)])
    def test_unavailable(self):
        for field in (CLASSIC,SHELL):
            with self.subTest(field=field), self.assertRaises(RuntimeError): resolve_field([replace(field,usable=False)])
    def test_sequence(self):
        p=FakePicker(); self.assertEqual(submit_path(p,'test-Ω.tm'),'shell')
        self.assertEqual(p.calls,['activate','snapshot','snapshot',('write',14),'snapshot',('read',14),'snapshot',('confirm',1),'closed'])
    def test_changed_before_or_after_write(self):
        for stage in (2,3,4):
            p=FakePicker(change_at=stage)
            with self.subTest(stage=stage), self.assertRaises(RuntimeError): submit_path(p,'test.tm')
            self.assertNotIn(('confirm',1),p.calls)
            if stage==2: self.assertNotIn(('write',14),p.calls)
    def test_wrong_readback(self):
        p=FakePicker(wrong_read=True)
        with self.assertRaisesRegex(RuntimeError,'readback'): submit_path(p,'test.tm')
        self.assertNotIn(('confirm',1),p.calls)
    def test_failed_close(self):
        p=FakePicker(fail_close=True)
        with self.assertRaisesRegex(RuntimeError,'did not close'): submit_path(p,'test.tm')
        self.assertEqual(p.calls.count(('confirm',1)),1)

if __name__ == '__main__': unittest.main()
