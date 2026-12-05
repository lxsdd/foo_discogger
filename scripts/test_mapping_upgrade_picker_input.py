"""Input sequencing and Unicode payloads, with synthetic native input edges."""
import unittest
from mapping_upgrade_picker_input import click_exact, type_exact, keyboard_events, unicode_units


class FakeInput:
    def __init__(self, fault=None):
        self.fault, self.actions, self.calls = fault, [], 0
        self.guards = 0
    def guard(self):
        self.guards += 1
        if self.fault == ('guard', self.guards): raise RuntimeError('identity changed')
    def point(self,h):
        self.calls += 1
        return (10,20) if self.fault != ('point',self.calls) else (11,20)
    def move(self,point): self.actions.append(('move',point))
    def cursor(self): return (99,99) if self.fault=='cursor' else (10,20)
    def mouse_click(self): self.actions.append('click')
    def wait_focus(self,h):
        if self.fault=='wait-focus': raise RuntimeError('focus timeout')
        self.actions.append(('focus',h))
    def select_all(self,h): self.actions.append(('select',h))
    def focused(self,h): return self.fault!='focus'
    def selected_all(self,h): return self.fault!='selection'
    def send(self,events):
        if self.fault=='send': raise RuntimeError('partial input')
        self.actions.append(('keys',len(events)))


class InputTests(unittest.TestCase):
    def test_exact_unicode_units(self):
        self.assertEqual(unicode_units('AΩ😀'),(65,937,0xd83d,0xde00))
        events=keyboard_events('AΩ😀')
        self.assertEqual([(v.type,v.ki.wVk,v.ki.wScan,v.ki.dwFlags) for v in events],
                         [(1,0,u,f) for u in (65,937,0xd83d,0xde00) for f in (4,6)])
    def test_invalid_path_before_click(self):
        for path in ('','x\0y','x'*259,'😀'*130):
            api=FakeInput()
            with self.subTest(path=repr(path)[:40]), self.assertRaises(RuntimeError): type_exact(api,7,path,api.guard)
            self.assertEqual(api.actions,[])
    def test_exact_click(self):
        api=FakeInput();click_exact(api,7,api.guard)
        self.assertEqual(api.guards,2);self.assertEqual(api.actions,[('move',(10,20)),'click'])
    def test_target_or_cursor_changed(self):
        for fault in (('point',2),'cursor'):
            api=FakeInput(fault)
            with self.subTest(fault=fault),self.assertRaises(RuntimeError): click_exact(api,7,api.guard)
            self.assertNotIn('click',api.actions)
    def test_guard_changes_before_click(self):
        for n in (1,2):
            api=FakeInput(('guard',n))
            with self.subTest(n=n),self.assertRaises(RuntimeError):click_exact(api,7,api.guard)
            self.assertNotIn('click',api.actions)
    def test_type_sequence(self):
        api=FakeInput();type_exact(api,7,'Ω.tm',api.guard)
        self.assertEqual(api.guards,4)
        self.assertEqual(api.actions,[('move',(10,20)),'click',('focus',7),('select',7),('keys',8)])
    def test_focus_or_selection_loss_blocks_keys(self):
        for fault in ('wait-focus','focus','selection',('guard',3),('guard',4)):
            api=FakeInput(fault)
            with self.subTest(fault=fault),self.assertRaises(RuntimeError):type_exact(api,7,'Ω.tm',api.guard)
            self.assertFalse(any(isinstance(a,tuple) and a[0]=='keys' for a in api.actions))
    def test_partial_input_not_retried(self):
        api=FakeInput('send')
        with self.assertRaisesRegex(RuntimeError,'partial input'):type_exact(api,7,'Ω.tm',api.guard)
        self.assertEqual(api.actions.count('click'),1)

if __name__ == '__main__': unittest.main()
