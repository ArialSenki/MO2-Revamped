"""The save tool's window handlers that were left: the wizard card in an older
wizard, a profile record that cannot be written, the main window's route menu
(refused, unreadable and unverifiable changes), the online switch and the
age of a save."""

from __future__ import annotations

import os
from pathlib import Path
from unittest import mock

from PyQt6.QtWidgets import QCheckBox, QComboBox, QDialog, QFrame, QLabel, QMenu, QVBoxLayout, QWidget

from eldenring_mo2_tools import save_isolation

import test_cov_tools_create_dialog as create_dialog
import test_cov_tools_save_windows as windows
from test_cov_tools_save_routes import ACCOUNT, ToolCase, write

Tool = save_isolation.EldenRingMo2SaveIsolation


class Wizard(ToolCase):
    def test_a_card_with_no_place_in_the_layout_is_added_at_the_end(self):
        wizard = create_dialog.Wizard()
        self.addCleanup(wizard.dialog.deleteLater)
        wizard.save_checkbox.parentWidget().layout().removeWidget(wizard.save_checkbox)
        self.tool._inject_create_instance_dialog(wizard.dialog, wizard.save_checkbox)
        self.assertIsNotNone(wizard.dialog.findChild(QWidget, Tool.CreateInstanceCardName))

    def test_an_older_wizard_is_resized_for_the_card(self):
        wizard = create_dialog.Wizard()
        self.addCleanup(wizard.dialog.deleteLater)
        wizard.dialog.setProperty("mo2RevampedFitsPages", False)
        self.tool._inject_create_instance_dialog(wizard.dialog, wizard.save_checkbox)
        self.assertGreaterEqual(wizard.dialog.width(), 540)
        self.assertGreaterEqual(wizard.dialog.height(), 480)

    def test_relayout_of_a_card_in_its_holder(self):
        dialog = QDialog()
        self.addCleanup(dialog.deleteLater)
        QVBoxLayout(dialog)
        holder = QWidget(dialog)
        QVBoxLayout(holder)
        dialog.layout().addWidget(holder)
        card = QFrame(holder)
        holder.layout().addWidget(card)
        Tool._relayout_dialog(dialog, card)
        Tool._relayout_dialog(dialog, None)


class NamedProfile(ToolCase):
    def test_a_path_that_is_not_inside_its_source_is_refused(self):
        save = write(self.steam / ACCOUNT / "ER0000.sl2")
        with mock.patch.object(Path, "relative_to", lambda self, *_a, **_k: Path("..") / "ER0000.sl2"):
            with self.assertRaisesRegex(ValueError, "outside its source folder"):
                self.tool._create_named_save_profile(self.profile, Tool.ProfileIsolated, "Run", save, self.steam)

    def test_a_profile_whose_record_cannot_be_written_is_removed(self):
        save = write(self.steam / ACCOUNT / "ER0000.sl2")
        with mock.patch.object(save_isolation.os, "replace", side_effect=OSError("denied")), \
                mock.patch.object(Path, "unlink", side_effect=OSError("held")):
            with self.assertRaises(OSError):
                self.tool._create_named_save_profile(self.profile, Tool.ProfileIsolated, "Run", save, self.steam)
        root = self.profile / "save_profiles"
        self.assertEqual([p.name for p in root.iterdir() if p.is_dir()], [])


class MainWindow(windows.WindowCase):
    def setUp(self):
        super().setUp()
        # a queued look runs at once: no event loop here
        patcher = mock.patch.object(save_isolation.QTimer, "singleShot", lambda _ms, run: run())
        patcher.start()
        self.addCleanup(patcher.stop)

    @staticmethod
    def combo(dialog):
        return dialog.findChild(QComboBox, "saveIsolationGameProfileCombo")

    def test_a_profile_that_cannot_say_whether_it_has_local_saves(self):
        calls = []

        def local_saves(_profile):
            calls.append(1)
            if len(calls) == 2:
                raise RuntimeError("odd")
            return False

        self.run_steps(lambda dialog: dialog.reject())
        with mock.patch.object(type(self.organizer.profile()), "localSavesEnabled", local_saves):
            self.tool.display()
        self.assert_steps_done()

    def test_a_save_older_than_today_says_when(self):
        save = write(self.profile / "saves" / ACCOUNT / "ER0000.sl2")
        old = save.stat().st_mtime - 5 * 86400
        os.utime(save, (old, old))
        seen = []

        def window(dialog):
            seen.extend(label.text() for label in dialog.findChildren(QLabel))
            dialog.reject()

        self.run_steps(window)
        self.tool.display()
        self.assertTrue(any("last saved " in text and "today" not in text for text in seen), seen)

    def test_the_online_switch_and_a_launch_file_that_cannot_be_written(self):
        write(self.organizer.base / "ModOrganizer.ini",
              "[customExecutables]\nsize=1\n1\\title=Reforged\n1\\binary=C:/G/ReforgedLauncher.exe\n")
        self.organizer.add_mod("Reforged", ["DLLs/reforged.dll"])
        Tool._save_mode_directory(self.profile, Tool.ProfileIsolated)

        def switch(dialog):
            return next(box for box in dialog.findChildren(QCheckBox) if box.toolTip() == "Separate online saves")

        def window(dialog):
            assert switch(dialog).isChecked()
            switch(dialog).setChecked(False)
            # rebuilt with the shared wording; turned on again with the file locked
            assert not switch(dialog).isChecked()
            with mock.patch.object(Tool, "_write_launch_file", side_effect=OSError("locked")):
                switch(dialog).setChecked(True)
            dialog.reject()

        self.run_steps(window)
        self.tool.display()
        self.assert_steps_done()
        self.assertEqual(self.notices[-1][0], "Could not save")

    def test_a_backup_that_cannot_be_read_is_listed_by_name(self):
        backup = self.profile / "saves Backups" / "auto" / "20261101-120000"
        write(backup / ACCOUNT / "ER0000.sl2")
        real = Path.rglob

        def rglob(path, pattern):
            if path == backup:
                raise OSError("denied")
            return real(path, pattern)

        self.run_steps(lambda dialog: dialog.reject())
        with mock.patch.object(Path, "rglob", rglob):
            self.tool.display()
        self.assert_steps_done()

    @staticmethod
    def trigger(dialog, text):
        menu = dialog.findChild(QMenu)
        next(action for action in menu.actions() if action.text() == text).triggered.emit(False)

    def test_profile_actions_with_nothing_to_act_on(self):
        Tool._save_mode_directory(self.profile, Tool.ProfileIsolated)

        def window(dialog):
            # a window closed without a name answers nothing; no profile to rename or delete
            with mock.patch.object(Tool, "_display_create_save_profile_dialog", return_value=None):
                self.trigger(dialog, "New save profile\u2026")
            self.trigger(dialog, "Rename\u2026")
            self.trigger(dialog, "Delete\u2026")
            dialog.reject()

        self.run_steps(window)
        self.tool.display()
        self.assert_steps_done()
        self.assertEqual(self.notices, [])

    def test_route_changes_that_are_refused_or_cannot_be_checked(self):
        dead = "d" * 32
        real_id = "a" * 32
        self.named_profile(self.profile / "save_profiles", real_id, "Real")
        Tool._save_mode_directory(self.profile, Tool.ProfileIsolated, dead)
        self.answers = [True]

        def window(dialog):
            profiles = self.combo(dialog)
            assert profiles.findData(dead) >= 0, "the missing profile is shown"
            # to the standard saves, then back to the one that is gone
            profiles.setCurrentIndex(profiles.findData(""))
            profiles.setCurrentIndex(profiles.findData(dead))
            assert self.notices[-1][0] == "Save profile unavailable", self.notices
            # a profile that is not on disk and not marked missing
            profiles.setCurrentIndex(profiles.findData(""))
            profiles.addItem("ghost", "e" * 32)
            profiles.setCurrentIndex(profiles.count() - 1)
            assert self.notices[-1][0] == "Save profile unavailable", self.notices
            profiles.setCurrentIndex(profiles.findData(""))
            # the stored route cannot be read
            real_read = Tool._read_save_profile_id_directory.__func__
            failed = []

            def read_id(cls, directory, mode):
                if not failed:
                    failed.append(1)
                    raise RuntimeError("odd")
                return real_read(cls, directory, mode)

            with mock.patch.object(Tool, "_read_save_profile_id_directory", classmethod(read_id)):
                profiles.setCurrentIndex(profiles.findData(real_id))
            assert self.notices[-1][0] == "Could not read route", self.notices
            # nothing changed: only the details are refreshed
            dialog.findChild(QComboBox, "saveIsolationModeCombo").currentIndexChanged.emit(0)
            dialog.reject()

        self.run_steps(window)
        self.tool.display()
        self.assert_steps_done()

    def test_a_route_that_is_not_what_was_written(self):
        Tool._save_mode_directory(self.profile, Tool.ProfileIsolated)
        written = []
        real_save = Tool._save_mode.__func__
        real_read = Tool._read_mode.__func__

        def save(cls, profile, mode, save_profile_id=None):
            real_save(cls, profile, mode, save_profile_id)
            written.append(mode)

        def read(cls, profile):
            return "somewhere else" if written else real_read(cls, profile)

        def window(dialog):
            mode = dialog.findChild(QComboBox, "saveIsolationModeCombo")
            with mock.patch.object(Tool, "_save_mode", classmethod(save)), \
                    mock.patch.object(Tool, "_read_mode", classmethod(read)):
                windows.choose(mode, Tool.InstanceShared)
            dialog.reject()

        self.run_steps(window)
        self.tool.display()
        self.assert_steps_done()
        self.assertEqual(self.notices[-1][0], "Could not save route")
