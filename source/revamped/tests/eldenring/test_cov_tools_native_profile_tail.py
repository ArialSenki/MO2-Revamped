"""The native DLL profile tool's last branches: the row menu of the load order
table, detected DLLs listed under two spellings, a list item with no DLL, and
PE files whose export table is too big, cut short or ends past its section."""

from __future__ import annotations

import tempfile
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from PyQt6.QtCore import QPoint
from PyQt6.QtWidgets import QAbstractButton, QMenu, QTableWidget, QTreeWidget, QTreeWidgetItem

from eldenring_mo2_tools import native_profile_tool

import test_cov_tools_native_profile as base

Tool = base.Tool
make_pe = base.make_pe


class Menu(base.NativeCase):
    def setUp(self):
        super().setUp()
        patcher = mock.patch.object(native_profile_tool, "QDialog", base.DrivenDialog)
        patcher.start()
        self.addCleanup(patcher.stop)
        base.DrivenDialog.steps = []
        self.addCleanup(lambda: setattr(base.DrivenDialog, "steps", []))

    def test_the_row_menu(self):
        self.organizer.add_mod("A", [])
        self.write_dll("A", "a.dll", make_pe(["Init"]))
        self.write_dll("A", "DLLs/b.dll", make_pe([]))
        self.config.write_text("[RevampedNativeProfile]\nnative_1 = a.dll\nmod_1 = A\n"
                               "native_2 = DLLs/b.dll\nmod_2 = A\n", encoding="utf-8")
        seen = {}
        started = []
        clipboard = mock.Mock()

        def menu_exec(menu, *_args):
            actions = [action for action in menu.actions() if not action.isSeparator()]
            seen.setdefault("texts", []).append([(action.text(), action.isEnabled()) for action in actions])
            for action in actions:
                if action.isEnabled():
                    action.trigger()

        def window(dialog):
            table = dialog.findChild(QTableWidget, "nativeLoadOrderTable")
            for row in (0, 1):
                point = QPoint(5, table.rowViewportPosition(row) + 3)
                table.customContextMenuRequested.emit(point)
            table.customContextMenuRequested.emit(QPoint(5, 100000))
            dialog.reject()

        base.DrivenDialog.steps = [window, lambda dialog: dialog.reject(), lambda dialog: dialog.reject()]
        with mock.patch.object(QMenu, "exec", menu_exec), \
                mock.patch.object(native_profile_tool.QProcess, "startDetached",
                                  lambda program, args: started.append((program, args))), \
                mock.patch.object(native_profile_tool.QApplication, "clipboard", staticmethod(lambda: clipboard)):
            self.tool.display()
        self.assertEqual(len(seen["texts"]), 2)
        first, second = seen["texts"]
        self.assertEqual([enabled for _text, enabled in first][:2], [False, True])
        self.assertEqual([enabled for _text, enabled in second][:2], [True, False])
        self.assertEqual(len(started), 2)
        # the first row's menu moved it down, so the second menu is of the same DLL again
        self.assertEqual([call.args[0] for call in clipboard.setText.call_args_list], ["a.dll", "a.dll"])


class Detected(base.NativeCase):
    def test_one_route_in_two_spellings_is_listed_once(self):
        self.organizer.add_mod("A", ["DLLs/a.dll"])
        with mock.patch.object(Tool, "_installed_dll_routes", return_value=["DLLs/a.dll", "dlls/A.dll"]):
            routes = [candidate["path"] for candidate in self.tool._detect_native_dlls()]
        self.assertEqual(len(routes), 1)

    def test_an_item_that_is_no_dll_is_skipped(self):
        tree = QTreeWidget()
        self.addCleanup(tree.deleteLater)
        item = QTreeWidgetItem(["a heading"])
        tree.addTopLevelItem(item)
        item.setSelected(True)
        table = QTableWidget(0, 4)
        Tool._populate_profile_table(table, [])
        self.tool._add_selected_candidates(tree, table)
        self.assertEqual(table.rowCount(), 0)


class PeLimits(base.NativeCase):
    def read(self, data, size=None):
        path = Path(tempfile.mkdtemp(prefix="er-pe-")) / "x.dll"
        path.write_bytes(data)
        if size is None:
            return Tool._read_pe_exports(path)
        with mock.patch.object(Path, "stat", lambda self, **_kw: SimpleNamespace(st_size=size)):
            return Tool._read_pe_exports(path)

    def test_a_file_cut_short_while_it_is_read(self):
        # the size said at the start is more than what is left to read
        with self.assertRaisesRegex(ValueError, "ended while reading"):
            self.read(make_pe(["Init"])[:0x210], size=10_000_000)

    def test_a_table_that_ends_past_its_section(self):
        end = len(make_pe(["Init"])) - 0x200
        with self.assertRaises(ValueError):
            self.read(make_pe(["Init"], export_rva=0x1000 + end - 8))
