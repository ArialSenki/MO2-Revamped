"""The save tool's small remaining branches: start-up hooks, the restart
request, focus changes, its message boxes, and the card of the profile
options. Message boxes are not shown (their exec is replaced)."""

from __future__ import annotations

import os
import stat
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from PyQt6.QtCore import QTimer
from PyQt6.QtWidgets import QApplication, QCheckBox, QComboBox, QDialog, QMessageBox, QWidget

from eldenring_mo2_tools import save_isolation

from fake_organizer import FakeOrganizer
from test_cov_tools_save_routes import ACCOUNT, ToolCase

Tool = save_isolation.EldenRingMo2SaveIsolation


class Hooks(ToolCase):
    def test_init_survives_an_organizer_without_a_base_path(self):
        organizer = FakeOrganizer()
        organizer.basePath = mock.Mock(side_effect=RuntimeError("not ready"))
        self.assertTrue(Tool().init(organizer))

    def test_a_profile_change_queues_the_pending_choice(self):
        with mock.patch.object(QTimer, "singleShot") as single:
            self.tool._on_profile_changed(None, None)
        single.assert_called_once()

    def test_the_ui_hooks_wait_for_the_managed_game(self):
        with mock.patch.object(QTimer, "singleShot") as single, \
                mock.patch.object(QApplication.instance(), "focusWindowChanged", create=True) as signal:
            self.tool._initialize_for_managed_game(None)
        signal.connect.assert_called_once()
        single.assert_called_once()

    def test_plugin_answers(self):
        self.assertTrue(self.tool.requirements())
        self.assertTrue(self.tool.icon().isNull())
        self.assertTrue(self.tool._dialog_ui_enabled())
        widget = QWidget()
        self.tool.setParentWidget(widget)
        widget.deleteLater()
        self.tool.setParentWidget(None)

    def test_restart_request_accepted_or_not(self):
        parent = QWidget()
        self.addCleanup(parent.deleteLater)
        self.tool.setParentWidget(parent)
        from eldenring_mo2_tools.save_isolation import QMetaObject

        for outcome, notices in ((None, 0), (False, 1), (RuntimeError("no slot"), 1)):
            self.notices.clear()
            with mock.patch.object(save_isolation, "QMetaObject") as meta:
                if isinstance(outcome, Exception):
                    meta.invokeMethod.side_effect = outcome
                else:
                    meta.invokeMethod.return_value = outcome
                self.tool._request_mo2_restart()
            self.assertEqual(len(self.notices), notices)
        self.tool.setParentWidget(None)
        self.notices.clear()
        self.tool._request_mo2_restart()
        self.assertEqual(len(self.notices), 1)

    def test_focus_changes_refresh_a_dialog_once(self):
        dialog = QDialog()
        self.addCleanup(dialog.deleteLater)
        with mock.patch.object(QApplication, "activeWindow", return_value=dialog), \
                mock.patch.object(QTimer, "singleShot") as single:
            self.tool._on_focus_window_changed(None)
            self.tool._on_focus_window_changed(None)
        single.assert_called_once()
        with mock.patch.object(QApplication, "activeWindow", return_value=None), \
                mock.patch.object(QTimer, "singleShot") as single:
            self.tool._on_focus_window_changed(None)
        single.assert_not_called()


class Boxes(ToolCase):
    def test_notices_and_questions(self):
        shown = []
        with mock.patch.object(QMessageBox, "exec", lambda box: shown.append(box.windowTitle())):
            for kind in ("info", "warning", "error", "help"):
                Tool._show_notice(self.tool, None, f"notice-{kind}", "text", kind)
            for kind in ("warning", "info", "error"):
                self.assertFalse(Tool._ask_confirmation(self.tool, None, f"ask-{kind}", "text",
                                                         "Yes", "No", kind, default_accept=kind == "info"))
        self.assertEqual(len(shown), 7)


class Card(ToolCase):
    def test_the_options_card_and_a_mode_it_does_not_know(self):
        parent = QWidget()
        self.addCleanup(parent.deleteLater)
        combo = QComboBox(parent)
        for mode in (Tool.ProfileIsolated, Tool.InstanceShared, Tool.GlobalShared):
            combo.addItem(mode, mode)
        Tool._select_dialog_mode(combo, Tool.GlobalShared)
        self.assertEqual(combo.currentData(), Tool.GlobalShared)
        Tool._select_dialog_mode(combo, "unknown")
        self.assertEqual(combo.currentData(), Tool.ProfileIsolated)
        Tool._hide_native_checkbox(None)
        Tool._set_create_checkbox(None, True)
        box = QCheckBox(parent)
        Tool._set_create_checkbox(box, True)
        self.assertTrue(box.isChecked())
        self.assertTrue(box.property("_eldenRingSaveUiHidden"))


class Transfers(ToolCase):
    def test_recovery_folders_with_strays_and_unreadable_ones(self):
        root = save_isolation.EldenRingMo2SaveDiagnose._recovery_folder().parent
        (root / "install").mkdir(parents=True)
        (root / "install" / "stray.txt").write_text("not a session")
        self.assertEqual(Tool._transfer_blocked_reason(), "")
        real = Path.iterdir

        def iterdir(path):
            if path.name == "install":
                raise OSError("denied")
            return real(path)

        with mock.patch.object(Path, "iterdir", iterdir):
            self.assertIn("still waiting", Tool._transfer_blocked_reason())

    def test_saves_that_are_odd_files_or_repeated_or_outside_the_root(self):
        root = Path(tempfile.mkdtemp(prefix="er-xfer-"))
        (root / ACCOUNT).mkdir()
        save = root / ACCOUNT / "ER0000.sl2"
        save.write_bytes(b"x")
        # a link is not a save
        with mock.patch.object(Tool, "_is_reparse_point", return_value=True):
            self.assertEqual(Tool._list_transferable_saves(root), [])
        # a file that is not a regular one, or can't be looked at
        real = os.lstat
        folder_mode = stat.S_IFDIR | 0o755

        def odd(path, *args, **kwargs):
            if str(path).endswith("ER0000.sl2"):
                return os.stat_result((folder_mode,) + tuple(real(path))[1:])
            return real(path, *args, **kwargs)

        with mock.patch.object(save_isolation.os, "lstat", odd), \
                mock.patch.object(Tool, "_is_reparse_point", return_value=False):
            self.assertEqual(Tool._list_transferable_saves(root), [])

        def denied(path, *args, **kwargs):
            if str(path).endswith("ER0000.sl2"):
                raise OSError("denied")
            return real(path, *args, **kwargs)

        with mock.patch.object(save_isolation.os, "lstat", denied), \
                mock.patch.object(Tool, "_is_reparse_point", return_value=False):
            self.assertEqual(Tool._list_transferable_saves(root), [])
        # the same file listed twice, and one that isn't below the root
        elsewhere = Path(tempfile.mkdtemp(prefix="er-other-"))
        (elsewhere / "ER0001.sl2").write_bytes(b"y")
        walked = [(str(root / ACCOUNT), [], ["ER0000.sl2", "ER0000.sl2"]),
                  (str(elsewhere), [], ["ER0001.sl2"])]
        with mock.patch.object(save_isolation.os, "walk", return_value=iter([(str(root), [ACCOUNT], [])] + walked)):
            found = Tool._list_transferable_saves(root)
        self.assertEqual(len(found), 2)

    def test_export_stops_when_the_game_starts_while_the_folder_is_chosen(self):
        with mock.patch.object(Tool, "_transfer_blocked_reason", side_effect=["", "running"]), \
                mock.patch.object(save_isolation, "QFileDialog") as dialog:
            dialog.getExistingDirectory.return_value = str(self.appdata)
            self.tool._export_all_saves(None)
        self.assertEqual(self.notices[-1][2], "warning")

    def test_the_instance_window_sources_without_a_profile(self):
        self.organizer.profile = mock.Mock(side_effect=AttributeError("none"))
        self.assertIsInstance(self.tool._create_instance_save_sources((".sl2",)), list)

    def test_the_instance_window_without_its_card(self):
        dialog = QDialog()
        self.addCleanup(dialog.deleteLater)
        self.tool._refresh_create_instance_save_sources(dialog)
        self.assertEqual(self.tool._create_instance_save_suffixes(dialog), (".sl2",))
        card = QWidget(dialog)
        card.setObjectName(self.tool.CreateInstanceCardName)
        self.tool._fill_create_instance_save_sources(dialog, card)
