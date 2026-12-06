"""Original menu-to-picker routing, with synthetic native menu and HWND edges."""
from types import SimpleNamespace
import unittest
from unittest.mock import patch
from mapping_upgrade_host import NativeMappingDialog
from mapping_upgrade_oracle import EvidenceError
from test_mapping_upgrade_popup import FakePopup


class MenuPickerBridgeTests(unittest.TestCase):
    def run_bridge(self, label, title, *, wrong_class=False, wrong_owner=False,
                   failed_selection=False, absent_picker=False):
        dialog = object.__new__(NativeMappingDialog)
        dialog.pending_picker = None
        events = []
        owner, button, picker = 10, 11, 20
        api = FakePopup(label, fail_click=failed_selection)
        def control(h, cid, kind):
            events.append(('control', h, cid, kind))
            return button
        def find(titles, allowed_extra):
            events.append(('find', titles, allowed_extra))
            return picker if not absent_picker else None
        def wait(test, label):
            events.append(('wait', label))
            result = test()
            if not result: raise RuntimeError('simulated picker timeout')
            return result
        def cls(h):
            events.append(('class', h))
            return 'Other' if wrong_class else '#32770'
        def get_window(h, cmd):
            events.append(('owner', h, cmd))
            return owner + 1 if wrong_owner else owner
        dialog.control, dialog.find, dialog.wait, dialog.cls = control, find, wait, cls
        dialog.u = SimpleNamespace(GetWindow=get_window)
        with patch('mapping_upgrade_host.NativeMappingPopup', return_value=api) as constructor:
            if failed_selection or absent_picker:
                with self.assertRaises(RuntimeError): dialog.menu(owner, label, title)
            elif wrong_class or wrong_owner:
                with self.assertRaisesRegex(EvidenceError, 'wrong file picker owner/class'):
                    dialog.menu(owner, label, title)
            else:
                self.assertEqual(dialog.menu(owner, label, title), picker)
            constructor.assert_called_once_with(dialog, owner, button)
        self.assertEqual(dialog.pending_picker, None if (wrong_class or wrong_owner or failed_selection or absent_picker) else (picker, owner, title))
        self.assertEqual(events[0], ('control', owner, 1019, 'Button'))
        if failed_selection:
            self.assertEqual(events, [('control', owner, 1019, 'Button')])
            self.assertEqual(api.actions, ['open','wait','move','snapshot'])
        else:
            self.assertEqual(events[1:3], [('wait', title), ('find', (title,), ('Tag Mapping','Tag Mapping (PWT)'))])
            self.assertEqual(api.actions[-1][0], 'click')
            if not absent_picker:
                self.assertEqual(events[3], ('class', picker))
                if not wrong_class: self.assertEqual(events[4], ('owner', picker, 4))
            else: self.assertEqual(len(events), 3)

    def test_exact_export_and_append_routes(self):
        for label, title in [('Export...', 'Save to file...'), ('Append from ...', 'Append from file...')]:
            with self.subTest(label=label): self.run_bridge(label, title)

    def test_wrong_owner_rejected(self):
        self.run_bridge('Export...', 'Save to file...', wrong_owner=True)

    def test_wrong_class_rejected(self):
        self.run_bridge('Append from ...', 'Append from file...', wrong_class=True)

    def test_menu_failure_never_waits_for_picker(self):
        self.run_bridge('Export...', 'Save to file...', failed_selection=True)

    def test_missing_picker_rejected(self):
        self.run_bridge('Append from ...', 'Append from file...', absent_picker=True)
