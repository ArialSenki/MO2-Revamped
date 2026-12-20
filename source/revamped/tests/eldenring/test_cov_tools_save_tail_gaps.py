"""The save tool's last small branches: stray restore copies, loose saves,
the new-instance card's sources, the dialog refresh's early exits, a mode file
that can't be written, and a Steam folder on another drive."""

from __future__ import annotations

import os
import tempfile
from datetime import datetime, timedelta
from pathlib import Path
from unittest import mock

from PyQt6.QtWidgets import QApplication, QComboBox, QDialog

from eldenring_mo2_tools import save_isolation

from test_cov_tools_create_dialog import CardCase, Wizard
from test_cov_tools_save_restore import PendingModes
from test_cov_tools_save_routes import ACCOUNT, ToolCase, write
from test_cov_tools_save_windows import WindowCase

Tool = save_isolation.EldenRingMo2SaveIsolation
Diagnose = save_isolation.EldenRingMo2SaveDiagnose


class Loose(ToolCase):
    def test_a_loose_save_that_is_a_link_is_skipped(self):
        root = Path(tempfile.mkdtemp(prefix="er-loose-"))
        write(root / "ER0000.sl2", b"x")
        with mock.patch.object(Tool, "_is_reparse_point", return_value=False):
            self.assertEqual(len(Tool._list_transferable_saves(root)), 1)
        with mock.patch.object(Tool, "_is_reparse_point", staticmethod(lambda path: Path(path).suffix == ".sl2")):
            self.assertEqual(Tool._list_transferable_saves(root), [])


class Stray(ToolCase):
    def old_copy(self):
        route = self.profile / "saves"
        copy = write(route / ACCOUNT / ".er0000.sl2.restoring", b"x")
        later = mock.Mock()
        later.now.return_value = datetime.now() + timedelta(hours=1)
        return route, copy, later

    def test_a_leftover_copy_is_removed_and_one_that_stays_is_noted(self):
        route, copy, later = self.old_copy()
        with mock.patch.object(save_isolation, "datetime", later):
            self.tool._sweep_stray_restore_copies(route, set())
        self.assertFalse(copy.exists())
        route, copy, later = self.old_copy()
        with mock.patch.object(save_isolation, "datetime", later), \
                mock.patch.object(Path, "unlink", side_effect=OSError("in use")), \
                mock.patch.object(save_isolation, "qInfo") as info:
            self.tool._sweep_stray_restore_copies(route, set())
        self.assertTrue(any("could not remove" in call[0][0] for call in info.call_args_list))

    def test_folders_that_cant_be_listed(self):
        route = self.profile / "saves"
        write(route / ACCOUNT / "ER0000.sl2")
        real = Path.iterdir

        def iterdir(path):
            if path.name == ACCOUNT:
                raise OSError("denied")
            return real(path)

        with mock.patch.object(Path, "iterdir", iterdir):
            self.tool._sweep_stray_restore_copies(route, set())
        with mock.patch.object(Path, "iterdir", side_effect=OSError("denied")):
            self.tool._sweep_stray_restore_copies(route, set())


class Card(CardCase):
    def test_a_native_combo_follows_the_card(self):
        wizard = Wizard()
        self.addCleanup(wizard.dialog.deleteLater)
        combo = QComboBox(wizard.dialog)
        combo.setObjectName("eldenRingSaveMode")
        combo.addItem("a", Tool.ProfileIsolated)
        combo.addItem("b", Tool.GlobalShared)
        self.tool._sync_native_create_instance_mode(wizard.dialog, Tool.GlobalShared)
        self.assertEqual(combo.currentData(), Tool.GlobalShared)
        self.tool._sync_native_create_instance_mode(wizard.dialog, "unknown")

    def test_the_refresh_stops_early(self):
        hidden = QDialog()
        self.addCleanup(hidden.deleteLater)
        self.tool._refresh_mo2_dialogs()
        with mock.patch.object(QApplication, "instance", return_value=None):
            self.tool._refresh_mo2_dialogs()
        self.tool._EldenRingMo2SaveIsolation__refreshing_dialogs = True
        try:
            self.tool._refresh_mo2_dialogs()
        finally:
            self.tool._EldenRingMo2SaveIsolation__refreshing_dialogs = False


class Modes(PendingModes):
    def test_the_instance_shared_folder_that_cant_be_listed(self):
        Tool._path_instance_base = self.organizer.base
        elsewhere = Path(tempfile.mkdtemp(prefix="er-elsewhere-")) / "a" / "b"
        (self.organizer.base / "Elden Ring Shared Saves").mkdir()
        with mock.patch.object(Path, "iterdir", side_effect=OSError("denied")):
            self.assertEqual(Tool._instance_shared_directory_from_path(elsewhere),
                             self.organizer.base / "Elden Ring Shared Saves")

    def test_a_mode_file_that_cant_be_written_leaves_no_temporary_file(self):
        with mock.patch.object(save_isolation.os, "replace", side_effect=PermissionError("locked")), \
                self.assertRaises(PermissionError):
            Tool._save_mode_directory(self.profile, Tool.ProfileIsolated)
        self.assertEqual([p.name for p in self.profile.glob(".*")], [])

    def test_a_steam_folder_on_another_drive_has_its_recovery_beside_its_target(self):
        other = Path("Z:/elsewhere/EldenRing")
        real = Path.resolve

        def resolve(path, strict=False):
            if path.name == save_isolation._game()["save_dir"]:
                return other
            return real(path, strict=strict)

        with mock.patch.object(Path, "resolve", resolve):
            folder = Diagnose._recovery_folder()
        self.assertEqual(folder.parent, other.parent / ".MO2RevampedSaveRecovery")

    def test_saves_whose_account_folder_cant_be_listed(self):
        root = self.profile / "saves"
        account = root / ACCOUNT
        write(account / "ER0000.sl2")
        real = Path.iterdir

        def iterdir(path):
            if path == account:
                raise OSError("denied")
            return real(path)

        with mock.patch.object(Path, "iterdir", iterdir):
            self.assertFalse(Diagnose._has_saves(root))


class CreateWindow(WindowCase):
    def open(self, step):
        self.run_steps(step)
        self.tool._display_create_save_profile_dialog(self.profile, Tool.ProfileIsolated)
        self.assert_steps_done()

    def test_sources_that_fail_or_are_odd(self):
        def step(dialog):
            source = dialog.findChild(QComboBox, "saveProfileSourceCombo")
            assert source.count() == 1
            dialog.reject()

        with mock.patch.object(Tool, "_create_instance_save_sources", side_effect=OSError("denied")):
            self.open(step)
        odd = [("empty", Path("C:/a/ER0000.sl2"), ""), ("short", Path("ER0000.sl2"), "a/b/c/ER0000.sl2")]
        with mock.patch.object(Tool, "_create_instance_save_sources", return_value=odd):
            self.open(step)

    def test_a_save_that_is_read_while_the_game_runs_is_refused(self):
        write(self.steam / ACCOUNT / "ER0000.sl2", b"steam")
        from PyQt6.QtWidgets import QAbstractButton, QLineEdit

        def step(dialog):
            source = dialog.findChild(QComboBox, "saveProfileSourceCombo")
            source.setCurrentIndex(source.count() - 1)
            dialog.findChild(QLineEdit, "saveProfileNameEdit").setText("Run")
            with mock.patch.object(Tool, "_transfer_blocked_reason", staticmethod(lambda: "running")):
                dialog.findChild(QAbstractButton, "saveProfileCreateButton").click()
            dialog.reject()

        self.open(step)
        self.assertEqual(self.notices[-1][0], "Close the game first")
