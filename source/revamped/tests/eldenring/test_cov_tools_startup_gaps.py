"""The startup options tool when MO2 can't say which game it manages, and a
save whose leftover can't be removed."""

from __future__ import annotations

from pathlib import Path
from unittest import mock

from PyQt6 import sip
from PyQt6.QtWidgets import QWidget

from eldenring_mo2_tools import startup_tool

from test_cov_tools_startup_stub import Options


class Gaps(Options):
    def test_a_manager_that_cant_answer(self):
        with mock.patch.object(self.organizer, "managedGame", side_effect=RuntimeError("closing")):
            self.tool._follow_managed_game()
            self.tool.display()
            self.assertEqual(self.tool._bridge_log_name(), "EldenRingMO2Bridge")
        self.assertEqual(startup_tool._game_name, "Elden Ring")

    def test_the_parent_window_is_kept(self):
        parent = QWidget()
        self.addCleanup(sip.delete, parent)
        self.tool.setParentWidget(parent)
        with mock.patch.object(startup_tool.os, "replace", side_effect=PermissionError("locked")):
            self.accept()
        self.assertIs(self.QMessageBox.critical.call_args[0][0], parent)

    def test_a_leftover_that_cant_be_removed(self):
        with mock.patch.object(startup_tool.os, "replace", side_effect=PermissionError("locked")), \
                mock.patch.object(Path, "unlink", side_effect=OSError("in use")):
            self.accept()
        self.assertTrue(self.QMessageBox.critical.called)
