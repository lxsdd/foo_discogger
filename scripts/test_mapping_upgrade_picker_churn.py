"""Exercise the actual HWND inventory and action fences with a synthetic Win32 boundary."""
import ctypes as c
from dataclasses import dataclass
import unittest
from unittest.mock import patch
from mapping_upgrade_picker import NativeFilePicker, submit_path, MAPPING_TITLES
from mapping_upgrade_picker_input import NativePickerInput, click_exact


@dataclass
class Window:
    kind: str
    parent: int
    cid: int = 0
    owned: bool = True
    enabled: bool = True
    visible: bool = True
    style: int = 0x50010000


class FakeWin32:
    def __init__(self):
        self.nodes = {1: Window('#32770', 0), 2: Window('#32770', 0),
                      3: Window('DUIViewWndClassName', 2), 4: Window('DirectUIHWND', 3),
                      5: Window('FloatNotifySink', 4), 6: Window('ComboBox', 5),
                      7: Window('Edit', 6, 1001), 8: Window('Button', 2, 1)}
        self.foreground = 2
        self.owner = 1
        self.extra = []
        self.after_write = lambda: None
        self.after_read = lambda: None
        self.actions = []
        self.value = ''
        self.rect = (10, 20, 30, 40)
        self.hit = 7
    def GetWindowRect(self, h, out):
        if not self.IsWindow(h): return False
        out._obj.left, out._obj.top, out._obj.right, out._obj.bottom = (0, 0, 100, 100) if h == 2 else self.rect
        return True
    def WindowFromPoint(self, point): return self.hit
    def IsWindow(self, h): return h in self.nodes
    def IsChild(self, p, h):
        seen = set()
        while h in self.nodes and h not in seen:
            seen.add(h); h = self.nodes[h].parent
            if h == p: return True
        return False
    def GetClassNameW(self, h, buf, size):
        if h not in self.nodes: return 0
        buf.value = self.nodes[h].kind
        return len(buf.value)
    def GetDlgCtrlID(self, h): return self.nodes[h].cid
    def GetParent(self, h): return self.nodes[h].parent
    def GetWindowLongW(self, h, idx): return self.nodes[h].style
    def IsWindowVisible(self, h): return self.IsWindow(h) and self.nodes[h].visible
    def IsWindowEnabled(self, h): return self.IsWindow(h) and self.nodes[h].enabled
    def GetWindow(self, h, mode): return self.owner if h == 2 and mode == 4 else 0
    def GetForegroundWindow(self): return self.foreground
    def EnumChildWindows(self, p, cb, arg):
        for h in [x for x in self.nodes if self.IsChild(p,x)] + self.extra:
            if not cb(h, arg): break
        return 0  # EnumChildWindows return value is not a completion receipt
    def SendMessageTimeoutW(self, h, msg, wp, lp, flags, timeout, result):
        if msg == 0x000C:
            self.actions.append(('write', h)); self.value = c.wstring_at(lp)
            result._obj.value = 1; self.after_write()
        elif msg == 0x000D:
            self.actions.append(('read', h)); data = c.create_unicode_buffer(self.value)
            c.memmove(lp, c.addressof(data), c.sizeof(data))
            result._obj.value = len(self.value); self.after_read()
        else: raise AssertionError('unexpected window message')
        return 1


class FakeDialog:
    def __init__(self, u): self.u = u
    def owned(self,h): return h in self.u.nodes and self.u.nodes[h].owned
    def cls(self,h): return self.u.nodes[h].kind
    def find(self,titles,extras=()): return 1 if titles == MAPPING_TITLES else 2
    def activate(self,h): self.u.foreground=h
    def control(self,h,cid,kind):
        if h != 2 or cid != 1 or not self.owned(8) or self.cls(8) != kind or not self.u.IsWindowEnabled(8):
            raise RuntimeError('invalid confirmation control')
        return 8
    def click(self,h): self.u.actions.append(('confirm',h)); self.u.nodes.pop(2)
    def wait(self,test,label,timeout=15):
        value = test()
        if not value: raise RuntimeError(label)
        return value


class FocusInput:
    """Only the Win32 input boundary is synthetic; picker/fences stay original."""
    def __init__(self, windows, on_focus):
        self.u, self.on_focus = windows, on_focus
    def point(self, h, *, expected_point=None): return (10, 20)
    def move(self, point): pass
    def cursor(self): return (10, 20)
    def mouse_click(self): self.u.actions.append(('focus-click', 7))
    def wait_focus(self, h): self.on_focus()
    def select_all(self, h): self.u.actions.append(('select', h))
    def focused(self, h): return True
    def selected_all(self, h): return True
    def send(self, events):
        raw = b''.join(int(v.ki.wScan).to_bytes(2, 'little') for v in events[::2])
        self.u.value = raw.decode('utf-16-le')
        self.u.actions.append(('unicode', self.u.value))


class ChurnTests(unittest.TestCase):
    def setUp(self):
        self.u = FakeWin32()
        self.p = NativeFilePicker.__new__(NativeFilePicker)
        self.p.u, self.p.d, self.p.picker, self.p.owner, self.p.title = self.u, FakeDialog(self.u), 2, 1, 'Save to file...'
        self.p.callback = lambda f: f
        self.p.last_target = self.p.entered_path = None
        self.p.entry_attempted = False
        self.p.field_diagnostics = []
        def enter(edit, path):
            self.u.actions.append(('write', edit)); self.u.value = path
            self.u.after_write()
        def confirm(button, guard):
            guard(); self.p.d.click(button)
        self.p.enter_path, self.p.click_confirm = enter, confirm
        for name, value in [('set_last_error', lambda v: None), ('get_last_error', lambda: 0)]:
            p=patch.object(c,name,value,create=True);p.start();self.addCleanup(p.stop)
    def submit(self): return submit_path(self.p,'C:\\runner\\test-Ω.tm')
    def assert_no_confirm(self): self.assertNotIn(('confirm',8),self.u.actions)
    def test_unrelated_churn_after_write(self):
        def churn():
            self.u.extra=[99,100]  # destroyed and reparented handles
            self.u.nodes[100]=Window('Edit',1,1001)
            self.u.nodes[30]=Window('AutoComplete',2,owned=False)
            self.u.nodes[31]=Window('Edit',30,1001,owned=False)
            self.u.nodes[32]=Window('ToolbarWindow32',2,1001,owned=False)
        self.u.after_write=churn
        self.assertEqual(self.submit(),'shell')
        self.assertEqual(self.u.actions,[('write',7),('read',7),('read',7),('confirm',8)])
    def test_classic_with_unrelated_foreign_control(self):
        self.u.nodes[7]=Window('Edit',2,0x480)
        self.u.nodes[30]=Window('ToolbarWindow32',2,1001,owned=False)
        self.assertEqual(self.submit(),'classic')
    def test_foreign_matching_candidate(self):
        self.u.nodes[30]=Window('Edit',6,1001,owned=False)
        with self.assertRaisesRegex(RuntimeError,'foreign or changed'): self.submit()
        self.assertEqual(self.u.actions,[])
    def test_foreign_matching_ancestor(self):
        self.u.nodes[5].owned=False
        with self.assertRaisesRegex(RuntimeError,'foreign or changed'): self.submit()
        self.assertEqual(self.u.actions,[])
    def test_foreign_selected_edit_after_write(self):
        self.u.after_write=lambda:setattr(self.u.nodes[7],'owned',False)
        with self.assertRaisesRegex(RuntimeError,'foreign or changed'): self.submit()
        self.assert_no_confirm()
    def test_lost_selected_edit(self):
        self.u.after_write=lambda:self.u.nodes.pop(7)
        with self.assertRaisesRegex(RuntimeError,'missing or ambiguous'): self.submit()
        self.assert_no_confirm()
    def test_replaced_selected_edit(self):
        def change(): self.u.nodes[70]=self.u.nodes.pop(7)
        self.u.after_write=change
        with self.assertRaisesRegex(RuntimeError,'target changed'): self.submit()
        self.assert_no_confirm()
    def test_same_edit_reparented_to_equivalent_combobox(self):
        def change():
            self.u.nodes[60]=self.u.nodes.pop(6);self.u.nodes[7].parent=60
        self.u.after_write=change
        with self.assertRaisesRegex(RuntimeError,'target changed'): self.submit()
        self.assert_no_confirm()
    def test_hidden_or_readonly_after_write(self):
        for attr,value in [('visible',False),('enabled',False),('style',0x50010800),('style',0x50010020)]:
            with self.subTest(attr=attr,value=value):
                self.setUp()
                self.u.nodes[7]=Window('Edit',6,1001)
                self.u.actions.clear()
                self.u.after_write=lambda:setattr(self.u.nodes[7],attr,value)
                with self.assertRaisesRegex(RuntimeError,'unavailable'): self.submit()
                self.assert_no_confirm()
    def test_duplicate_matching_candidate_after_write(self):
        self.u.after_write=lambda:self.u.nodes.update({70:Window('Edit',6,1001)})
        with self.assertRaisesRegex(RuntimeError,'ambiguous'): self.submit()
        self.assert_no_confirm()
    def test_foreground_or_owner_loss(self):
        for attr in ('foreground','owner'):
            with self.subTest(attr=attr):
                self.u.foreground,self.u.owner=2,1
                self.u.actions.clear();self.u.after_write=lambda:setattr(self.u,attr,99)
                with self.assertRaises(RuntimeError): self.submit()
                self.assert_no_confirm()
    def test_path_changes_after_first_readback(self):
        self.u.after_read=lambda:setattr(self.u,'value','C:\\wrong.tm')
        with self.assertRaisesRegex(RuntimeError,'path changed before confirmation'): self.submit()
        self.assert_no_confirm()
    def test_bounded_inventory(self):
        self.u.extra=list(range(100,400))
        with self.assertRaisesRegex(RuntimeError,'exceeds bound'): self.submit()
        self.assertEqual(self.u.actions,[])
    def test_duplicate_enumeration_is_not_a_valid_inventory(self):
        self.u.extra=[7]
        with self.assertRaisesRegex(RuntimeError,'duplicate file picker descendant'): self.submit()
        self.assertEqual(self.u.actions,[])

    def test_documented_filename_combo(self):
        self.u.nodes[6]=Window('ComboBox',2,0x47c)
        self.u.nodes[7]=Window('Edit',6,0)
        self.assertEqual(self.submit(),'filename-combo')
        self.assertIn(('confirm',8),self.u.actions)
    def test_documented_filename_comboex(self):
        self.u.nodes[5]=Window('ComboBoxEx32',2,0x47c)
        self.u.nodes[7]=Window('Edit',6,0)
        self.assertEqual(self.submit(),'filename-combo')
    def test_combo_wrong_id_refused(self):
        self.u.nodes[6]=Window('ComboBox',2,0x47b)
        self.u.nodes[7]=Window('Edit',6,0)
        with self.assertRaisesRegex(RuntimeError,'initial native filename control'): self.submit()
        self.assertEqual(self.u.actions,[])
    def test_combo_in_search_branch_refused(self):
        self.u.nodes[5]=Window('SearchEditBoxWrapperClass',2)
        self.u.nodes[6]=Window('ComboBox',5,0x47c)
        self.u.nodes[7]=Window('Edit',6,0)
        with self.assertRaisesRegex(RuntimeError,'initial native filename control'): self.submit()
        self.assertEqual(self.u.actions,[])
    def test_combo_foreign_ancestor_refused(self):
        self.u.nodes[6]=Window('ComboBox',2,0x47c,owned=False)
        self.u.nodes[7]=Window('Edit',6,0)
        with self.assertRaisesRegex(RuntimeError,'foreign or changed'): self.submit()
        self.assertEqual(self.u.actions,[])
    def test_combo_id_changes_after_write(self):
        self.u.nodes[6]=Window('ComboBox',2,0x47c)
        self.u.nodes[7]=Window('Edit',6,0)
        self.u.after_write=lambda:setattr(self.u.nodes[6],'cid',0x47b)
        with self.assertRaisesRegex(RuntimeError,'missing or ambiguous'): self.submit()
        self.assert_no_confirm()
    def test_initial_child_not_yet_created(self):
        field=self.u.nodes.pop(7)
        original=self.p.d.wait
        def delayed(test,label,timeout=15):
            if label == 'initial native filename control':
                self.assertEqual(timeout,5)
                self.assertIsNone(test())
                self.assertEqual(self.u.actions,[])
                self.u.nodes[7]=field
            return original(test,label,timeout)
        self.p.d.wait=delayed
        self.assertEqual(self.submit(),'shell')
    def test_initial_child_not_yet_enabled(self):
        self.u.nodes[7].enabled=False
        original=self.p.d.wait
        def delayed(test,label,timeout=15):
            if label == 'initial native filename control':
                self.assertIsNone(test())
                self.assertEqual(self.u.actions,[])
                self.u.nodes[7].enabled=True
            return original(test,label,timeout)
        self.p.d.wait=delayed
        self.assertEqual(self.submit(),'shell')
    def test_initial_duplicate_not_retried(self):
        self.u.nodes[70]=Window('Edit',6,1001)
        calls=[]
        def wait(test,label,timeout=15):
            calls.append(label)
            return test()
        self.p.d.wait=wait
        with self.assertRaisesRegex(RuntimeError,'missing or ambiguous'):self.submit()
        self.assertEqual(calls,['initial native filename control'])
        self.assertEqual(self.u.actions,[])
    def test_loss_after_write_not_retried(self):
        self.u.after_write=lambda:self.u.nodes.pop(7)
        original=self.p.d.wait
        calls=[]
        def wait(test,label,timeout=15):
            calls.append(label)
            return original(test,label,timeout)
        self.p.d.wait=wait
        with self.assertRaisesRegex(RuntimeError,'missing or ambiguous'):self.submit()
        self.assertEqual(calls,['initial native filename control',
                                'native filename pre-write readiness'])
        self.assert_no_confirm()
    def test_shell_ancestor_id_change_blocks_confirmation(self):
        self.u.after_write=lambda:setattr(self.u.nodes[6],'cid',999)
        with self.assertRaisesRegex(RuntimeError,'target changed'):self.submit()
        self.assert_no_confirm()

    def real_entry(self, on_focus, on_wait):
        # Exercise original enter_path -> type_exact -> original check_edit,
        # with actual HWND inventory/role checks at the synthetic OS boundary.
        self.p.enter_path = NativeFilePicker.enter_path.__get__(self.p)
        original_wait = self.p.d.wait
        def wait(test, label, timeout=15):
            if label == 'native filename edit readiness':
                self.assertEqual(timeout, 3)
                value = test()
                if value:
                    return value
                self.assertFalse(any(x[0] == 'unicode' for x in self.u.actions))
                on_wait()
            return original_wait(test, label, timeout)
        self.p.d.wait = wait
        return patch('mapping_upgrade_picker.NativePickerInput',
                     return_value=FocusInput(self.u, on_focus))

    def test_focus_readonly_transition_before_unicode(self):
        with self.real_entry(lambda: setattr(self.u.nodes[7], 'style', 0x50010800),
                             lambda: setattr(self.u.nodes[7], 'style', 0x50010000)):
            self.assertEqual(self.submit(), 'shell')
        self.assertEqual([x for x in self.u.actions if x[0] == 'unicode'],
                         [('unicode', 'C:\\runner\\test-Ω.tm')])
        self.assertIn(('confirm', 8), self.u.actions)

    def test_focus_disabled_transition_before_unicode(self):
        with self.real_entry(lambda: setattr(self.u.nodes[7], 'enabled', False),
                             lambda: setattr(self.u.nodes[7], 'enabled', True)):
            self.assertEqual(self.submit(), 'shell')
        self.assertEqual(sum(x[0] == 'unicode' for x in self.u.actions), 1)

    def test_focus_unavailable_timeout_sends_no_unicode(self):
        with self.real_entry(lambda: setattr(self.u.nodes[7], 'enabled', False), lambda: None):
            with self.assertRaisesRegex(RuntimeError, 'native filename edit readiness'):
                self.submit()
        self.assertFalse(any(x[0] == 'unicode' for x in self.u.actions))
        self.assert_no_confirm()

    def test_focus_readiness_never_retargets_replacement(self):
        def replace():
            self.u.nodes[70] = self.u.nodes.pop(7)
            self.u.nodes[70].enabled = True
        with self.real_entry(lambda: setattr(self.u.nodes[7], 'enabled', False), replace):
            with self.assertRaisesRegex(RuntimeError, 'unsafe filename edit action'):
                self.submit()
        self.assertFalse(any(x[0] == 'unicode' for x in self.u.actions))
        self.assert_no_confirm()

    def test_focus_readiness_never_accepts_foreign_or_reparented(self):
        for change in ('foreign', 'reparented'):
            with self.subTest(change=change):
                self.setUp()
                def mutate():
                    self.u.nodes[7].enabled = True
                    if change == 'foreign': self.u.nodes[7].owned = False
                    else:
                        self.u.nodes[60] = self.u.nodes.pop(6)
                        self.u.nodes[7].parent = 60
                with self.real_entry(lambda: setattr(self.u.nodes[7], 'enabled', False), mutate):
                    with self.assertRaises(RuntimeError): self.submit()
                self.assertFalse(any(x[0] == 'unicode' for x in self.u.actions))
                self.assert_no_confirm()

    def test_focus_readiness_foreground_loss_is_not_retried(self):
        with self.real_entry(lambda: setattr(self.u.nodes[7], 'enabled', False),
                             lambda: setattr(self.u, 'foreground', 99)):
            with self.assertRaisesRegex(RuntimeError, 'lost foreground'): self.submit()
        self.assertFalse(any(x[0] == 'unicode' for x in self.u.actions))
        self.assert_no_confirm()

    def snapshot_transition(self, attr, unavailable, recover, *, second_snapshot=True):
        original_control = self.p.d.control
        original_wait = self.p.d.wait
        calls = 0
        def control(*args):
            nonlocal calls
            calls += 1
            if calls == (2 if second_snapshot else 1):
                setattr(self.u.nodes[7], attr, unavailable)
            return original_control(*args)
        def wait(test, label, timeout=15):
            if label == 'native filename snapshot readiness':
                self.assertEqual(timeout, 3)
                self.assertFalse(test())
                self.assertEqual(self.u.actions, [])
                recover()
            return original_wait(test, label, timeout)
        self.p.d.control, self.p.d.wait = control, wait

    def test_snapshot_transient_same_field_before_entry(self):
        for attr, unavailable, available in [('enabled', False, True),
                ('visible', False, True), ('style', 0x50010800, 0x50010000),
                ('style', 0x50010020, 0x50010000)]:
            for second in (False, True):
                with self.subTest(attr=attr, unavailable=unavailable, second=second):
                    self.setUp()
                    self.snapshot_transition(attr, unavailable,
                        lambda: setattr(self.u.nodes[7], attr, available),
                        second_snapshot=second)
                    self.assertEqual(self.submit(), 'shell')
                    self.assertEqual(self.u.actions, [('write',7),('read',7),('read',7),('confirm',8)])

    def test_snapshot_readiness_timeout_before_entry(self):
        self.snapshot_transition('enabled', False, lambda: None)
        with self.assertRaisesRegex(RuntimeError, 'native filename snapshot readiness'):
            self.submit()
        self.assertEqual(self.u.actions, [])

    def test_snapshot_readiness_identity_failures_before_entry(self):
        for mode in ('replace', 'foreign', 'reparent', 'duplicate', 'foreground', 'owner', 'button'):
            with self.subTest(mode=mode):
                self.setUp()
                def change():
                    self.u.nodes[7].enabled = True
                    if mode == 'replace': self.u.nodes[70] = self.u.nodes.pop(7)
                    elif mode == 'foreign': self.u.nodes[7].owned = False
                    elif mode == 'reparent':
                        self.u.nodes[60] = self.u.nodes.pop(6)
                        self.u.nodes[7].parent = 60
                    elif mode == 'duplicate': self.u.nodes[70] = Window('Edit', 6, 1001)
                    elif mode == 'foreground': self.u.foreground = 99
                    elif mode == 'owner': self.u.owner = 99
                    else:
                        old = self.p.d.control
                        self.p.d.control = lambda *args: 80 if old(*args) == 8 else 8
                self.snapshot_transition('enabled', False, change)
                with self.assertRaises(RuntimeError): self.submit()
                self.assertEqual(self.u.actions, [])

    def test_snapshot_readiness_does_not_retry_after_write(self):
        original_control = self.p.d.control
        original_wait = self.p.d.wait
        def control(*args):
            if self.p.entered_path is not None: self.u.nodes[7].enabled = False
            return original_control(*args)
        def wait(test, label, timeout=15):
            self.assertNotEqual(label, 'native filename snapshot readiness')
            return original_wait(test, label, timeout)
        self.p.d.control, self.p.d.wait = control, wait
        with self.assertRaisesRegex(RuntimeError, 'filename edit changed'): self.submit()
        self.assertEqual(self.u.actions, [('write',7)])

    def actual_click(self, before_point, recover, hwnd=7):
        # Original picker and point/click fences, synthetic OS input only.
        self.p.snapshot()
        api = NativePickerInput.__new__(NativePickerInput)
        api.p, api.d, api.u = self.p, self.p.d, self.u
        moves, clicks, waits = [], [], []
        api.move = lambda point: moves.append(point)
        api.cursor = lambda: moves[-1]
        api.mouse_click = lambda: clicks.append(hwnd)
        self.clicks, self.click_waits = clicks, waits
        original_wait = self.p.d.wait
        def wait(test, label, timeout=15):
            if label != 'native filename click readiness':
                return original_wait(test, label, timeout)
            self.assertEqual(timeout, 3)
            waits.append(label)
            value = test()
            if value is not None: return value
            self.assertEqual(clicks, [])
            recover()
            return original_wait(test, label, timeout)
        self.p.d.wait = wait
        calls = 0
        def guard():
            nonlocal calls
            calls += 1
            self.p.check_edit(7)
            before_point(calls)
        click_exact(api, hwnd, guard)
        return clicks

    def test_click_transient_same_edit(self):
        for attr, unavailable, available in [('enabled', False, True),
                ('visible', False, True), ('style', 0x50010800, 0x50010000)]:
            for stage in (1, 2):
                with self.subTest(attr=attr, stage=stage):
                    self.setUp()
                    self.assertEqual(self.actual_click(
                        lambda n: setattr(self.u.nodes[7], attr, unavailable) if n == stage else None,
                        lambda: setattr(self.u.nodes[7], attr, available)), [7])
                    self.assertEqual(len(self.click_waits), 2)

    def test_click_readiness_timeout_no_input(self):
        with self.assertRaisesRegex(RuntimeError, 'native filename click readiness'):
            self.actual_click(lambda n: setattr(self.u.nodes[7], 'enabled', False), lambda: None)
        self.assertEqual(self.clicks, [])

    def test_click_replacement_or_foreign_is_terminal(self):
        for mode in ('replace', 'foreign', 'reparent', 'foreground'):
            with self.subTest(mode=mode):
                self.setUp()
                def change(n):
                    if mode == 'replace': self.u.nodes[70] = self.u.nodes.pop(7)
                    elif mode == 'foreign': self.u.nodes[7].owned = False
                    elif mode == 'foreground': self.u.foreground = 99
                    else:
                        self.u.nodes[60] = self.u.nodes.pop(6)
                        self.u.nodes[7].parent = 60
                with self.assertRaises(RuntimeError):
                    self.actual_click(change, lambda: self.fail('identity failure retried'))
                self.assertEqual(self.clicks, [])

    def test_click_hit_test_failure_no_input(self):
        with self.assertRaisesRegex(RuntimeError, 'hit-test mismatch'):
            self.actual_click(lambda n: setattr(self.u, 'hit', 99),
                              lambda: self.fail('hit-test failure retried'))
        self.assertEqual(self.clicks, [])

    def test_click_post_move_hit_transient_exact_recovery(self):
        self.assertEqual(self.actual_click(
            lambda n: setattr(self.u, 'hit', 99) if n == 2 else None,
            lambda: setattr(self.u, 'hit', 7)), [7])
        self.assertEqual(len(self.click_waits), 2)

    def test_click_post_move_hit_persistent_no_input(self):
        with self.assertRaisesRegex(RuntimeError, 'native filename click readiness'):
            self.actual_click(lambda n: setattr(self.u, 'hit', 99) if n == 2 else None,
                              lambda: None)
        self.assertEqual(self.clicks, [])

    def test_click_post_move_geometry_change_during_hit_wait_no_input(self):
        def recover():
            self.u.hit = 7
            self.u.rect = (11,20,31,40)
        with self.assertRaisesRegex(RuntimeError, 'click target changed'):
            self.actual_click(lambda n: setattr(self.u, 'hit', 99) if n == 2 else None,
                              recover)
        self.assertEqual(self.clicks, [])

    def test_click_geometry_change_no_input(self):
        with self.assertRaisesRegex(RuntimeError, 'click target changed'):
            self.actual_click(lambda n: setattr(self.u, 'rect', (11,20,31,40)) if n == 2 else None,
                              lambda: self.fail('geometry failure retried'))
        self.assertEqual(self.clicks, [])

    def test_confirm_never_waits_on_disabled_button(self):
        with self.assertRaisesRegex(RuntimeError, 'target readiness'):
            self.actual_click(lambda n: setattr(self.u.nodes[8], 'enabled', False),
                              lambda: self.fail('confirmation retried'), hwnd=8)
        self.assertEqual(self.clicks, [])
        self.assertEqual(self.click_waits, [])

    def write_transition(self, attr, unavailable, recover):
        original_write, original_wait = self.p.write, self.p.d.wait
        def write(edit, path):
            # Both original snapshots succeeded; change readiness at the
            # actual write() entry which failed in SDK job 146905666958.
            setattr(self.u.nodes[7], attr, unavailable)
            return original_write(edit, path)
        def wait(test, label, timeout=15):
            if label == 'native filename pre-write readiness':
                self.assertEqual(timeout, 3)
                self.assertFalse(test())
                self.assertEqual(self.u.actions, [])
                recover()
            return original_wait(test, label, timeout)
        self.p.write, self.p.d.wait = write, wait

    def test_write_entry_transient_same_field(self):
        for attr, unavailable, available in [('enabled', False, True),
                ('visible', False, True), ('style', 0x50010800, 0x50010000),
                ('style', 0x50010020, 0x50010000)]:
            with self.subTest(attr=attr):
                self.setUp()
                self.write_transition(attr, unavailable,
                    lambda: setattr(self.u.nodes[7], attr, available))
                self.assertEqual(self.submit(), 'shell')
                self.assertEqual(self.u.actions,
                    [('write',7),('read',7),('read',7),('confirm',8)])

    def test_write_entry_permanent_unavailability_sends_no_input(self):
        self.write_transition('enabled', False, lambda: None)
        with self.assertRaisesRegex(RuntimeError, 'native filename pre-write readiness'):
            self.submit()
        self.assertEqual(self.u.actions, [])

    def test_write_never_replays_an_entered_path(self):
        self.p.snapshot()
        self.p.write(7, 'C:\\runner\\first.tm')
        first_actions = list(self.u.actions)
        with self.assertRaisesRegex(RuntimeError, 'text already entered'):
            self.p.write(7, 'C:\\runner\\second.tm')
        self.assertEqual(self.u.actions, first_actions)
        self.assertEqual(self.u.value, 'C:\\runner\\first.tm')

    def test_write_entry_identity_changes_are_terminal(self):
        for mode in ('replace', 'foreign', 'reparent', 'duplicate', 'foreground', 'owner', 'button'):
            with self.subTest(mode=mode):
                self.setUp()
                def change():
                    self.u.nodes[7].enabled = True
                    if mode == 'replace': self.u.nodes[70] = self.u.nodes.pop(7)
                    elif mode == 'foreign': self.u.nodes[7].owned = False
                    elif mode == 'reparent':
                        self.u.nodes[60] = self.u.nodes.pop(6)
                        self.u.nodes[7].parent = 60
                    elif mode == 'duplicate': self.u.nodes[70] = Window('Edit', 6, 1001)
                    elif mode == 'foreground': self.u.foreground = 99
                    elif mode == 'owner': self.u.owner = 99
                    else:
                        old = self.p.d.control
                        self.p.d.control = lambda *args: 80 if old(*args) == 8 else 8
                self.write_transition('enabled', False, change)
                with self.assertRaises(RuntimeError): self.submit()
                self.assertEqual(self.u.actions, [])

    def initial_readback_transition(self, mutate, recover):
        self.p.enter_path = NativeFilePicker.enter_path.__get__(self.p)
        input_api = FocusInput(self.u, lambda: None)
        send = input_api.send
        def send_then_mutate(events):
            send(events)
            mutate()
        input_api.send = send_then_mutate
        original_wait = self.p.d.wait
        def wait(test, label, timeout=15):
            if label == 'native filename text entry':
                self.assertEqual(timeout, 5)
                self.assertEqual(sum(x[0] == 'unicode' for x in self.u.actions), 1)
                self.assertFalse(test())
                self.assertFalse(any(x[0] == 'read' for x in self.u.actions))
                recover()
            return original_wait(test, label, timeout)
        self.p.d.wait = wait
        return patch('mapping_upgrade_picker.NativePickerInput', return_value=input_api)

    def test_initial_readback_transient_same_field(self):
        for attr, unavailable, available in [('enabled', False, True),
                ('visible', False, True), ('style', 0x50010800, 0x50010000),
                ('style', 0x50010020, 0x50010000)]:
            with self.subTest(attr=attr):
                self.setUp()
                with self.initial_readback_transition(
                        lambda: setattr(self.u.nodes[7], attr, unavailable),
                        lambda: setattr(self.u.nodes[7], attr, available)):
                    self.assertEqual(self.submit(), 'shell')
                self.assertEqual(sum(x[0] == 'unicode' for x in self.u.actions), 1)
                self.assertIn(('confirm',8), self.u.actions)

    def test_initial_readback_timeout_no_replay_or_confirmation(self):
        with self.initial_readback_transition(
                lambda: setattr(self.u.nodes[7], 'enabled', False), lambda: None):
            with self.assertRaisesRegex(RuntimeError, 'native filename text entry'):
                self.submit()
        self.assert_no_confirm()
        self.assertIsNone(self.p.entered_path)
        self.assertTrue(self.p.entry_attempted)
        self.u.nodes[7].enabled = True
        actions = list(self.u.actions)
        with self.assertRaisesRegex(RuntimeError, 'entry already attempted'):
            self.p.write(7, 'C:/runner/another.tm')
        self.assertEqual(self.u.actions, actions)

    def test_initial_readback_identity_changes_are_terminal(self):
        for mode in ('replace', 'foreign', 'reparent', 'duplicate', 'foreground', 'owner', 'button', 'cid'):
            with self.subTest(mode=mode):
                self.setUp()
                def change():
                    self.u.nodes[7].enabled = True
                    if mode == 'replace': self.u.nodes[70] = self.u.nodes.pop(7)
                    elif mode == 'foreign': self.u.nodes[7].owned = False
                    elif mode == 'reparent':
                        self.u.nodes[60] = self.u.nodes.pop(6)
                        self.u.nodes[7].parent = 60
                    elif mode == 'duplicate': self.u.nodes[70] = Window('Edit', 6, 1001)
                    elif mode == 'foreground': self.u.foreground = 99
                    elif mode == 'owner': self.u.owner = 99
                    elif mode == 'cid': self.u.nodes[7].cid = 1234
                    else:
                        old = self.p.d.control
                        self.p.d.control = lambda *args: 80 if old(*args) == 8 else 8
                with self.initial_readback_transition(
                        lambda: setattr(self.u.nodes[7], 'enabled', False), change):
                    with self.assertRaises(RuntimeError): self.submit()
                self.assert_no_confirm()
                self.assertFalse(any(x[0] == 'read' for x in self.u.actions))
                self.assertEqual(sum(x[0] == 'unicode' for x in self.u.actions), 1)

    def test_initial_readback_wrong_text_never_confirms(self):
        self.p.enter_path = NativeFilePicker.enter_path.__get__(self.p)
        input_api = FocusInput(self.u, lambda: None)
        send = input_api.send
        def wrong(events):
            send(events)
            self.u.value = 'C:/wrong.tm'
        input_api.send = wrong
        with patch('mapping_upgrade_picker.NativePickerInput', return_value=input_api):
            with self.assertRaisesRegex(RuntimeError, 'native filename text entry'):
                self.submit()
        self.assert_no_confirm()
        self.assertIsNone(self.p.entered_path)
        self.assertTrue(self.p.entry_attempted)
        self.assertEqual(sum(x[0] == 'unicode' for x in self.u.actions), 1)

if __name__ == '__main__': unittest.main()
