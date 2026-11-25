"""The Tools window's remaining handlers, driven through its menu and
buttons: save profile actions that stop early or fail, programs that start
outside the VFS, backups listed in the window, and Steam's saves still set
aside."""

from __future__ import annotations

import json
from pathlib import Path
from unittest import mock

from PyQt6.QtWidgets import QAbstractButton, QComboBox, QMenu

from eldenring_mo2_tools import save_isolation

from test_cov_tools_save_windows import ACCOUNT, ToolsWindow, WindowCase, button, choose, write

Tool = save_isolation.EldenRingMo2SaveIsolation


class ProfileActions(WindowCase):
    def actions(self, dialog):
        menu = dialog.findChild(QMenu)
        return {action.text(): action for action in menu.actions()}

    def test_rename_and_delete_stop_early(self):
        write(self.steam / ACCOUNT / "ER0000.sl2", b"steam")
        self.QInputDialog.getText.return_value = ("", False)

        def window(dialog):
            actions = self.actions(dialog)
            # no named profile selected
            actions["Rename…"].trigger()
            actions["Delete…"].trigger()
            actions["New save profile…"].trigger()
            # a rename that is cancelled
            actions["Rename…"].trigger()
            # a delete that is declined
            self.answers = [False]
            actions["Delete…"].trigger()

        def new_profile(dialog):
            dialog.findChild(QAbstractButton, "saveProfileCreateButton")
            from PyQt6.QtWidgets import QLineEdit

            dialog.findChild(QLineEdit, "saveProfileNameEdit").setText("Run")
            dialog.findChild(QAbstractButton, "saveProfileCreateButton").click()

        self.run_steps(window, new_profile)
        self.tool.display()
        self.assertEqual(len(Tool._read_named_save_profiles(self.profile, Tool.ProfileIsolated)), 1)

    def test_rename_and_delete_that_fail_or_find_the_game_started(self):
        write(self.steam / ACCOUNT / "ER0000.sl2", b"steam")
        self.QInputDialog.getText.return_value = ("Other", True)
        self.tool._create_named_save_profile(self.profile, Tool.ProfileIsolated, "Run")
        profile_id = Tool._read_named_save_profiles(self.profile, Tool.ProfileIsolated)[0][0]
        Tool._save_mode_directory(self.profile, Tool.ProfileIsolated, profile_id)

        def window(dialog):
            actions = self.actions(dialog)
            with mock.patch.object(Tool, "_rename_named_save_profile", side_effect=ValueError("taken")):
                actions["Rename…"].trigger()
            self.answers = [True]
            with mock.patch.object(Tool, "_delete_named_save_profile", side_effect=OSError("locked")):
                actions["Delete…"].trigger()
            # the game starts while the question is open
            state = {"asked": False}

            def ask(*a, **k):
                state["asked"] = True
                return True

            self.tool._ask_confirmation = ask
            with mock.patch.object(Tool, "_transfer_blocked_reason",
                                   staticmethod(lambda: "running" if state["asked"] else "")):
                actions["Delete…"].trigger()

        self.run_steps(window)
        self.tool.display()
        titles = [title for title, _m, _k in self.notices]
        self.assertIn("Could not rename", titles)
        self.assertIn("Could not delete", titles)
        self.assertEqual(len(Tool._read_named_save_profiles(self.profile, Tool.ProfileIsolated)), 1)


class Programs(WindowCase):
    def test_a_program_started_outside_the_vfs_is_switched_and_a_save_that_fails_is_told(self):
        write(self.steam / ACCOUNT / "ER0000.sl2")
        write(self.organizer.base / "ModOrganizer.ini",
              "[customExecutables]\nsize=2\n1\\title=Elden Ring\n1\\binary=C:/G/eldenring.exe\n"
              "2\\title=Launcher\n2\\binary=C:/G/start_protected_game.exe\n")

        def window(dialog):
            switches = [b for b in dialog.findChildren(QAbstractButton)
                        if b.property("fluentSwitch") and b.isEnabled()]
            for switch in switches:
                switch.click()
            with mock.patch.object(Tool, "_store_launch_method", side_effect=OSError("read-only")):
                for switch in switches:
                    switch.click()

        self.run_steps(window)
        self.tool.display()
        self.assertTrue(any(title == "Could not save" for title, _m, _k in self.notices))


class StatusAndBackups(WindowCase):
    def test_steam_saves_set_aside_and_backups_listed(self):
        write(self.steam / ACCOUNT / "ER0000.sl2", b"steam")
        write(self.profile / "saves" / ACCOUNT / "ER0000.sl2", b"profile")
        write(self.profile / "saves Backups" / "auto" / "20261101-120000" / ACCOUNT / "ER0000.sl2", b"old")
        write(self.profile / "saves Backups" / "auto" / "20261102-120000" / ACCOUNT / "ER0000.sl2", b"older")
        seen = []

        def window(dialog):
            restores = [b for b in dialog.findChildren(QAbstractButton) if b.text().startswith("Restore")]
            seen.append(len(restores))
            if restores:
                with mock.patch.object(Tool, "_display_restore_dialog") as show:
                    restores[0].click()
                seen.append(show.called)
            dialog.reject()

        self.run_steps(window)
        with mock.patch.object(save_isolation.EldenRingMo2SaveDiagnose, "_pending_sessions", return_value=[Path("x")]):
            self.tool.display()
        self.assert_steps_done()
        self.run_steps(lambda dialog: dialog.reject())
        with mock.patch.object(save_isolation, "_running_process_names", return_value={"eldenring.exe"}):
            self.tool.display()
        self.assertTrue(seen)

    def test_a_missing_named_profile_is_said(self):
        write(self.profile / Tool.ConfigFilename, "[Saves]\nmode = profile\nprofile_save_profile = " + "a" * 32 + "\n")
        self.run_steps(lambda dialog: dialog.reject())
        self.tool.display()
        self.assert_steps_done()
