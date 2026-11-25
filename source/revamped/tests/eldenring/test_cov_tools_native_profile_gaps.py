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
