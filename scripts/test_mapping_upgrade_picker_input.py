"""Input sequencing and Unicode payloads, with synthetic native input edges."""
import unittest
from types import SimpleNamespace
from mapping_upgrade_picker_input import click_exact, type_exact, keyboard_events, unicode_units, NativePickerInput


class FakeInput:
    def __init__(self, fault=None):
        self.fault, self.actions, self.calls = fault, [], 0
        self.guards = 0
    def guard(self):
        self.guards += 1
        if self.fault == ('guard', self.guards): raise RuntimeError('identity changed')
    def point(self,h, *, expected_point=None):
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

class FakeNativePoint:
    """Synthetic Win32 observation edge; actual point and click methods."""
    point = NativePickerInput.point
    _point = NativePickerInput._point
    def __init__(self, hits, *, identity_failure=None):
        self.p = self.d = self.u = self
        self.picker, self.last_target = 1, SimpleNamespace(edit=7)
        self.hits, self.actions = iter(hits), []
        self.identities, self.identity_failure = 0, identity_failure
    def identity(self):
        self.identities += 1
        if self.identities == self.identity_failure:
            raise RuntimeError('identity changed')
    def owned(self, hwnd): return hwnd in (7, 8)
    def live_child(self, hwnd): return self.owned(hwnd)
    def check_edit(self, hwnd, *, require_ready): return hwnd == 7
    def IsWindowVisible(self, hwnd): return True
    def IsWindowEnabled(self, hwnd): return True
    def GetWindowRect(self, hwnd, out):
        r = out._obj
        r.left, r.top, r.right, r.bottom = (0,0,100,100) if hwnd == 1 else (0,10,20,30)
        return True
    def WindowFromPoint(self, pt): return next(self.hits)
    def wait(self, test, label, timeout):
        if timeout != 3: raise AssertionError('unexpected readiness bound')
        for _ in range(3):
            result = test()
            if result: return result
        raise RuntimeError('native mapping timeout: ' + label)
    def guard(self): pass
    def move(self, point): self.actions.append(('move', point))
    def cursor(self): return (10,20)
    def mouse_click(self): self.actions.append('click')


class NativePointTests(unittest.TestCase):
    def test_transient_filename_hit_after_move(self):
        api = FakeNativePoint([7,99,7]); click_exact(api,7,api.guard)
        self.assertEqual(api.actions,[('move',(10,20)),'click'])
        self.assertEqual(api.identities,3)
    def test_persistent_filename_hit_blocks_click(self):
        api = FakeNativePoint([7,99,99,99])
        with self.assertRaisesRegex(RuntimeError,'native filename click readiness'): click_exact(api,7,api.guard)
        self.assertEqual(api.actions,[('move',(10,20))])
    def test_identity_loss_during_hit_wait_blocks_click(self):
        api = FakeNativePoint([7,99,7],identity_failure=3)
        with self.assertRaisesRegex(RuntimeError,'identity changed'): click_exact(api,7,api.guard)
        self.assertEqual(api.actions,[('move',(10,20))])
    def test_confirmation_hit_mismatch_stays_terminal(self):
        api = FakeNativePoint([8,99])
        with self.assertRaisesRegex(RuntimeError,'picker input hit-test mismatch'): click_exact(api,8,api.guard)
        self.assertEqual(api.actions,[('move',(10,20))])
    def test_initial_hit_never_safe_blocks_move(self):
        api = FakeNativePoint([99,7])
        with self.assertRaisesRegex(RuntimeError,'picker input hit-test mismatch'): click_exact(api,7,api.guard)
        self.assertEqual(api.actions,[])
        self.assertEqual(api.identities,1)

    def test_geometry_change_during_hit_wait(self):
        api = FakeNativePoint([7,99,7])
        original = api.GetWindowRect
        def changed(hwnd, out):
            result = original(hwnd, out)
            if hwnd == 7 and api.identities == 3:
                out._obj.left += 2; out._obj.right += 2
            return result
        api.GetWindowRect = changed
        with self.assertRaisesRegex(RuntimeError,'picker click target changed'): click_exact(api,7,api.guard)
        self.assertEqual(api.actions,[('move',(10,20))])

    def test_cursor_change_after_hit_wait(self):
        api = FakeNativePoint([7,99,7]); api.cursor = lambda: (11,20)
        with self.assertRaisesRegex(RuntimeError,'picker click target changed'): click_exact(api,7,api.guard)
        self.assertEqual(api.actions,[('move',(10,20))])


if __name__ == '__main__': unittest.main()
