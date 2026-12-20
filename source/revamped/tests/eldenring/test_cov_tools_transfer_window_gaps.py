"""The transfer window's remaining branches, and the restore of MO2's own
new-instance window."""

from __future__ import annotations

import subprocess
from pathlib import Path
from unittest import mock

from PyQt6.QtWidgets import (
    QCheckBox, QCommandLinkButton, QDialog, QGroupBox, QListWidget, QPushButton, QWidget,
)

from eldenring_mo2_tools import save_isolation

from test_cov_tools_save_windows import ACCOUNT, TransferWindow, write

Tool = save_isolation.EldenRingMo2SaveIsolation


class Gaps(TransferWindow):
    def route(self):
        return Tool._profile_route_id(self.profile)

    def test_nothing_selected_does_nothing(self):
        write(self.steam / ACCOUNT / "ER0000.sl2", b"steam")
        self.transfer(Tool.GlobalShared, self.route(), extra=lambda d: d.findChild(QListWidget, "saveTransferList").clear())
        self.assertEqual(self.notices, [])

    def test_a_file_that_is_not_a_known_save(self):
        write(self.steam / ACCOUNT / "ER0000.sl2", b"steam")
        suffixes = Tool._known_save_suffixes

        def extra(_dialog):
            Tool._known_save_suffixes = lambda tool: ()

        try:
            self.transfer(Tool.GlobalShared, self.route(), extra=extra)
        finally:
            Tool._known_save_suffixes = suffixes
        self.assertEqual(self.notices[-1][0], "Invalid save file")

    def test_saves_that_cant_be_compared(self):
        write(self.steam / ACCOUNT / "ER0000.sl2", b"steam")
        write(self.profile / "saves" / ACCOUNT / "ER0000.sl2", b"profile")
        with mock.patch.object(Tool, "_same_file_contents", side_effect=OSError("denied")):
            self.transfer(Tool.GlobalShared, self.route())
        self.assertEqual(self.notices[-1][0], "Could not compare saves")

    def test_the_game_starts_while_the_question_is_open(self):
        write(self.steam / ACCOUNT / "ER0000.sl2", b"steam")
        write(self.profile / "saves" / ACCOUNT / "ER0000.sl2", b"profile")
        state = {"asked": False}

        def ask(*args, **kwargs):
            state["asked"] = True
            return True

        self.tool._ask_confirmation = ask
        real = Tool._transfer_blocked_reason
        with mock.patch.object(Tool, "_transfer_blocked_reason",
                               staticmethod(lambda: "running" if state["asked"] else "")):
            self.transfer(Tool.GlobalShared, self.route(), answers=())
        self.assertEqual(self.notices[-1][0], "Save not copied")
        self.assertEqual((self.profile / "saves" / ACCOUNT / "ER0000.sl2").read_bytes(), b"profile")
        self.assertTrue(real)

    def test_a_bak_that_cant_be_copied_or_looked_at_and_a_leftover_that_stays(self):
        write(self.steam / ACCOUNT / "ER0000.sl2", b"steam")
        write(self.steam / ACCOUNT / "ER0000.sl2.bak", b"steam-bak")
        real_copy = save_isolation.shutil.copy2

        def copy(source, target, *args, **kwargs):
            if str(source).endswith(".bak"):
                raise OSError("disk full")
            return real_copy(source, target, *args, **kwargs)

        with mock.patch.object(save_isolation.shutil, "copy2", copy):
            self.transfer(Tool.GlobalShared, self.route())
        self.assertIn("could not be updated", self.notices[-1][1])
        real_unlink = Path.unlink

        def unlink(path, missing_ok=False):
            if path.name.endswith(".copying"):
                raise OSError("in use")
            return real_unlink(path, missing_ok=missing_ok)

        (self.profile / "saves" / ACCOUNT / "ER0000.sl2").unlink()
        with mock.patch.object(Path, "unlink", unlink):
            self.transfer(Tool.GlobalShared, self.route())
        real_is_file = Path.is_file

        def is_file(path):
            if path.name.endswith(".bak"):
                raise OSError("denied")
            return real_is_file(path)

        write(self.profile / "saves" / ACCOUNT / "ER0000.sl2", b"other")
        with mock.patch.object(Path, "is_file", is_file):
            self.transfer(Tool.GlobalShared, self.route())


class NativeDialog(TransferWindow):
    def test_mo2s_own_window_comes_back(self):
        dialog = QDialog()
        self.addCleanup(dialog.deleteLater)
        group = QGroupBox(dialog)
        group.setObjectName("eldenRingSaveIsolationGroup")
        transfer = QPushButton(dialog)
        transfer.setObjectName("transferButton")
        transfer.setProperty("_eldenRingOriginalTransferVisible", True)
        transfer.setProperty("_eldenRingOriginalTransferEnabled", True)
        boxes = []
        for name in ("localSavesBox", "profileSavesCheckbox"):
            box = QCheckBox(dialog)
            box.setObjectName(name)
            box.setProperty("_eldenRingSaveUiOriginalChecked", True)
            box.setProperty("_eldenRingSaveUiHidden", True)
            boxes.append(box)
        card = QWidget(dialog)
        card.setObjectName(self.tool.CreateInstanceCardName)
        self.tool._set_native_save_group_plugin_owned(dialog, True)
        self.assertTrue(group.isHidden())
        self.tool._restore_native_dialog(dialog)
        self.assertTrue(all(box.isChecked() for box in boxes))
        self.assertIsNone(transfer.property("_eldenRingOriginalTransferVisible"))
        self.assertFalse(dialog.property("_eldenRingSaveUiInjected"))

    def test_the_game_picked_in_the_wizard(self):
        dialog = QDialog()
        self.addCleanup(dialog.deleteLater)
        self.assertIsNone(self.tool._create_dialog_game_key(dialog))
        self.assertTrue(self.tool._is_elden_ring_create_dialog(dialog))
        with mock.patch.object(self.organizer, "managedGame", side_effect=RuntimeError("closing")):
            self.assertFalse(self.tool._active_instance_is_elden_ring())
        games = QWidget(dialog)
        games.setObjectName("games")
        button = QCommandLinkButton("Skyrim", games)
        button.setCheckable(True)
        button.setChecked(True)
        self.assertIsNone(self.tool._create_dialog_game_key(dialog))
        self.assertFalse(self.tool._is_elden_ring_create_dialog(dialog))
