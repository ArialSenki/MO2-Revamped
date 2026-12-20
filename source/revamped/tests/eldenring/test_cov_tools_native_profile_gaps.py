"""The native DLL profile tool's remaining small branches: its notices, a mod
folder that can't be resolved, a PE header that is too short, the parent
window, and the helper that decides which DLLs the game loads by itself."""

from __future__ import annotations

import struct
import tempfile
from pathlib import Path
from unittest import mock

from PyQt6 import sip
from PyQt6.QtWidgets import QMessageBox, QWidget

from eldenring_mo2_tools import native_profile_tool

from fake_organizer import FakeModList
from test_cov_tools_native_profile import NativeCase, Tool, make_pe


class Gaps(NativeCase):
    def test_a_notice_is_a_message_box(self):
        shown = []
        with mock.patch.object(QMessageBox, "exec", lambda box: shown.append((box.windowTitle(), box.icon()))):
            for kind in ("info", "warning", "error"):
                Tool._show_notice(None, f"t-{kind}", "text", kind)
        self.assertEqual([title for title, _icon in shown], ["t-info", "t-warning", "t-error"])
        self.assertEqual(len({icon for _title, icon in shown}), 3)

    def test_the_parent_window_is_kept(self):
        parent = QWidget()
        self.addCleanup(sip.delete, parent)
        self.tool.setParentWidget(parent)

    def test_other_games_open_nothing(self):
        self.organizer.managed = None
        self.tool.display()
        self.assertEqual(self.notices, [])

    def test_a_mod_whose_folder_cant_be_resolved(self):
        class Gone:
            def absolutePath(self):
                return str(Path(tempfile.gettempdir()) / "er-no-such-mod-folder")

        with mock.patch.object(FakeModList, "getMod", return_value=Gone()):
            self.assertIsNone(self.tool._physical_dll_path("X", "DLLs/a.dll"))
        with mock.patch.object(FakeModList, "getMod", return_value=None):
            self.assertIsNone(self.tool._physical_dll_path("X", "DLLs/a.dll"))

    def test_a_pe_with_a_short_optional_header(self):
        data = bytearray(make_pe(["Init"]))
        pe_offset = struct.unpack_from("<I", data, 0x3C)[0]
        struct.pack_into("<H", data, pe_offset + 20, 32)
        path = Path(tempfile.mkdtemp(prefix="er-pe-")) / "short.dll"
        path.write_bytes(bytes(data))
        with self.assertRaises(ValueError):
            Tool._read_pe_exports(path)

    def test_libraries_the_game_loads_by_itself_are_never_forced(self):
        self.assertTrue(Tool._never_forced("steam_api64.dll"))
        self.assertTrue(Tool._never_forced("dinput8.dll"))
        self.assertFalse(Tool._never_forced("mymod.dll"))


class DetectGaps(NativeCase):
    def test_mods_the_list_cant_give_or_whose_folder_is_gone(self):
        self.organizer.add_mod("A", ["DLLs/a.dll"])
        with mock.patch.object(FakeModList, "getMod", return_value=None):
            self.assertEqual(self.tool._detect_native_dlls(), [])
        gone = Path(tempfile.gettempdir()) / "er-gone-mod-folder"

        class Gone:
            def absolutePath(self):
                return str(gone)

        with mock.patch.object(FakeModList, "getMod", return_value=Gone()):
            self.assertEqual(self.tool._detect_native_dlls(), [])
        folder = Path(tempfile.mkdtemp(prefix="er-file-")) / "file"
        folder.write_text("x")

        class AFile:
            def absolutePath(self):
                return str(folder)

        with mock.patch.object(FakeModList, "getMod", return_value=AFile()):
            self.assertEqual(self.tool._detect_native_dlls(), [])

    def test_routes_that_are_odd_or_the_other_games_or_repeated(self):
        self.organizer.add_mod("A", ["DLLs/a.dll", "DLLs/nrsc.dll"])
        with mock.patch.object(Tool, "_installed_dll_routes",
                               return_value=["../escape.dll", "DLLs/a.dll", "DLLs/a.dll", "DLLs/nrsc.dll",
                                             "DLLs/missing.dll"]), \
                mock.patch.object(native_profile_tool, "qInfo") as info:
            found = self.tool._detect_native_dlls()
        self.assertEqual([c["path"] for c in found], ["DLLs/a.dll"])
        self.assertTrue(any("other game's Seamless" in call[0][0] for call in info.call_args_list))

    def test_the_game_plugin_missing_means_nothing_is_excluded(self):
        import builtins

        real = builtins.__import__

        def fake(name, *args, **kwargs):
            if name == "basic_games.games.game_eldenring_mo2":
                raise ImportError(name)
            return real(name, *args, **kwargs)

        with mock.patch.object(builtins, "__import__", fake):
            self.assertFalse(Tool._never_forced("steam_api64.dll"))


class PeGaps(NativeCase):
    def read(self, data):
        path = Path(tempfile.mkdtemp(prefix="er-pe-")) / "x.dll"
        path.write_bytes(data)
        return Tool._read_pe_exports(path)

    def test_a_short_directory_a_table_in_the_headers_and_one_past_its_section(self):
        data = bytearray(make_pe(["Init"]))
        pe_offset = struct.unpack_from("<I", data, 0x3C)[0]
        struct.pack_into("<H", data, pe_offset + 20, 100)
        with self.assertRaises(ValueError):
            self.read(bytes(data))
        # a table inside the headers (all zero): no names
        self.assertEqual(self.read(make_pe(["Init"], export_rva=0x10)), [])
        # a table that starts where its section ends
        with self.assertRaises(ValueError):
            self.read(make_pe(["Init"], export_rva=0x1000 + 0x40))

    def test_a_name_that_is_not_ascii_is_left_out(self):
        self.assertEqual(self.read(make_pe(["caf\xe9"])), [])


class TableGaps(NativeCase):
    def test_the_table_follows_its_size_and_shows_route_tooltips(self):
        from PyQt6.QtCore import QEvent, QPoint
        from PyQt6.QtGui import QHelpEvent, QResizeEvent
        from PyQt6.QtCore import QSize
        from PyQt6.QtWidgets import QTableWidgetItem

        table = native_profile_tool.NativeProfileTable("Nothing yet")
        self.addCleanup(table.deleteLater)
        table.resize(300, 200)
        table.resizeEvent(QResizeEvent(QSize(320, 220), QSize(300, 200)))
        table.insertRow(0)
        item = QTableWidgetItem("route")
        item.setToolTip("DLLs/full/route.dll")
        table.setItem(0, 2, item)
        table.setItem(0, 0, QTableWidgetItem("other column"))
        point = QPoint(5, 5)
        with mock.patch.object(table, "itemAt", return_value=item), \
                mock.patch.object(native_profile_tool.QToolTip, "showText") as show:
            event = QHelpEvent(QEvent.Type.ToolTip, point, point)
            self.assertTrue(table.eventFilter(table.viewport(), event))
        show.assert_called_once()
        with mock.patch.object(table, "itemAt", return_value=table.item(0, 0)), \
                mock.patch.object(native_profile_tool.QToolTip, "showText") as show:
            table.eventFilter(table.viewport(), QHelpEvent(QEvent.Type.ToolTip, point, point))
        show.assert_not_called()
