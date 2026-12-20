"""The restore window's remaining branches: nothing selected, the game started
while the question was open, backups that can't be listed, two backups, and
the check for interrupted restores run from a timer."""

from __future__ import annotations

from pathlib import Path
from unittest import mock

from PyQt6.QtWidgets import QListWidget

from eldenring_mo2_tools import save_isolation

from test_cov_tools_save_windows import ACCOUNT, RestoreWindow, button, write

Tool = save_isolation.EldenRingMo2SaveIsolation


class Gaps(RestoreWindow):
    def test_restore_with_nothing_selected(self):
        def step(dialog):
            dialog.findChild(QListWidget, "saveRestoreBackupList").clear()
            button(dialog, "Restore selected backup").click()
            button(dialog, "Close").click()

        self.run_steps(step)
        self.tool._display_restore_dialog(self.profile, None, self.route)
        self.assertEqual((self.route / ACCOUNT / "ER0000.sl2").read_bytes(), b"current")

    def test_the_game_starts_while_the_question_is_open(self):
        self.answers = [True]

        def step(dialog):
            button(dialog, "Restore selected backup").click()
            button(dialog, "Close").click()

        self.run_steps(step)
        with mock.patch.object(Tool, "_transfer_blocked_reason", side_effect=["", "running"]):
            self.tool._display_restore_dialog(self.profile, None, self.route)
        self.assertEqual(self.notices[-1][0], "Backup not restored")
        self.assertEqual((self.route / ACCOUNT / "ER0000.sl2").read_bytes(), b"current")

    def test_backups_that_cant_be_listed_or_described(self):
        real = Path.iterdir

        def iterdir(path):
            if path.name == "auto":
                raise OSError("denied")
            return real(path)

        def step(dialog):
            assert dialog.findChild(QListWidget, "saveRestoreBackupList").count() == 0
            button(dialog, "Close").click()

        self.run_steps(step)
        with mock.patch.object(Path, "iterdir", iterdir):
            self.tool._display_restore_dialog(self.profile, None, self.route)
        self.assert_steps_done()

        def step_empty(dialog):
            assert dialog.findChild(QListWidget, "saveRestoreBackupList").count() == 0
            button(dialog, "Close").click()

        self.run_steps(step_empty)
        with mock.patch.object(Tool, "_backup_label", side_effect=OSError("gone")):
            self.tool._display_restore_dialog(self.profile, None, self.route)
        self.assert_steps_done()

    def test_two_backups_the_route_of_the_profile_and_the_online_saves(self):
        write(self.profile / "saves Backups" / "auto" / "20261102-120000" / ACCOUNT / "ER0000.sl2", b"newer")
        (self.profile / "saves Backups" / "online").mkdir(parents=True)
        self.answers = [True]

        def step(dialog):
            backups = dialog.findChild(QListWidget, "saveRestoreBackupList")
            assert backups.count() == 2
            button(dialog, "Restore selected backup").click()
            button(dialog, "Close").click()

        self.run_steps(step)
        self.tool._display_restore_dialog(self.profile)
        self.assert_steps_done()

    def test_interrupted_restores_are_checked_from_a_timer(self):
        def step(dialog):
            button(dialog, "Close").click()

        def immediately(_delay, callback):
            callback()

        self.run_steps(step)
        with mock.patch.object(save_isolation.QTimer, "singleShot", immediately):
            self.tool._display_restore_dialog(self.profile, None, self.route)
        self.assert_steps_done()
        self.run_steps(step)
        with mock.patch.object(save_isolation.QTimer, "singleShot", immediately), \
                mock.patch.object(Tool, "_offer_to_finish_restores", side_effect=RuntimeError("odd")), \
                mock.patch.object(save_isolation, "qInfo") as info:
            self.tool._display_restore_dialog(self.profile, None, self.route)
        self.assertTrue(any("could not check for interrupted" in call[0][0] for call in info.call_args_list))
