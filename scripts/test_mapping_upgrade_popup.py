import unittest
from dataclasses import replace
from mapping_upgrade_popup import LABELS, COMMANDS, MenuSnapshot, select_popup


class FakePopup:
    def __init__(self, label, first=None, second=None, bad_cursor=False, fail_click=False):
        self.good = MenuSnapshot(10, 20, LABELS, COMMANDS[label], True, LABELS.index(label), (30, 40))
        self.first = self.good if first is None else first
        self.second = self.good if second is None else second
        self.bad_cursor = bad_cursor
        self.fail_click = fail_click
        self.actions = []
        self.point = None

    def open(self): self.actions.append('open')
    def wait_snapshot(self, label): self.actions.append('wait'); return self.first
    def move(self, point): self.actions.append('move'); self.point = point
    def snapshot(self, label): self.actions.append('snapshot'); return self.second
    def cursor(self): return (-1, -1) if self.bad_cursor else self.point
    def click(self, snapshot):
        if self.fail_click: raise RuntimeError('simulated input refusal')
        self.actions.append(('click', snapshot.command))


class PopupSelectionTests(unittest.TestCase):
    def test_exact_native_actions(self):
        for label, command in COMMANDS.items():
            with self.subTest(label=label):
                api = FakePopup(label)
                select_popup(api, label)
                self.assertEqual(api.actions, ['open','wait','move','snapshot',('click',command)])

    def test_invalid_initial_snapshot(self):
        for label in COMMANDS:
            good = FakePopup(label).good
            for change in (dict(hwnd=0), dict(menu=0), dict(labels=LABELS[::-1]),
                           dict(labels=LABELS+('Export...',)), dict(command=1),
                           dict(index=0), dict(enabled=False), dict(point=(1,))):
                with self.subTest(label=label,change=change):
                    api = FakePopup(label, first=replace(good, **change))
                    with self.assertRaises(RuntimeError): select_popup(api,label)
                    self.assertEqual(api.actions,['open','wait'])

    def test_popup_changes_after_cursor_move(self):
        for label in COMMANDS:
            good = FakePopup(label).good
            for change in (dict(hwnd=11), dict(menu=21), dict(labels=LABELS[::-1]),
                           dict(command=1), dict(index=0), dict(enabled=False), dict(point=(31,40))):
                with self.subTest(label=label,change=change):
                    api = FakePopup(label, second=replace(good, **change))
                    with self.assertRaises(RuntimeError): select_popup(api,label)
                    self.assertEqual(api.actions,['open','wait','move','snapshot'])

    def test_missing_popup(self):
        api = FakePopup('Export...'); api.first = None
        with self.assertRaises(RuntimeError): select_popup(api,'Export...')
        self.assertEqual(api.actions,['open','wait'])

    def test_popup_disappears_after_move(self):
        api = FakePopup('Export...'); api.second = None
        with self.assertRaises(RuntimeError): select_popup(api,'Export...')
        self.assertEqual(api.actions,['open','wait','move','snapshot'])

    def test_foreign_cursor(self):
        api = FakePopup('Export...', bad_cursor=True)
        with self.assertRaises(RuntimeError): select_popup(api,'Export...')
        self.assertEqual(api.actions,['open','wait','move','snapshot'])

    def test_unsupported_action_not_dispatched(self):
        api = FakePopup('Export...')
        with self.assertRaises(RuntimeError): select_popup(api,'Restore defaults')
        self.assertEqual(api.actions,[])

    def test_input_refusal_no_retry(self):
        api = FakePopup('Append from ...', fail_click=True)
        with self.assertRaises(RuntimeError): select_popup(api,'Append from ...')
        self.assertEqual(api.actions,['open','wait','move','snapshot'])


if __name__ == '__main__': unittest.main()
