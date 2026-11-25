"""The Reforged UI images tool: its identity, its window for each state of
the images, a Reforged that is turned off, and a MO2 that can't answer."""

from __future__ import annotations

from unittest import mock

from PyQt6.QtWidgets import QWidget

from basic_games.games.eldenring import reforged_ui
from eldenring_mo2_tools import reforged_ui_tool

from fake_organizer import FakeModList
from test_reforged_ui import ToolAndNotices, quiet_ui, reforged_mod, write_images


class Gaps(ToolAndNotices):
    def test_identity(self):
        tool, diagnose = self.tool, self.diagnose
        self.assertEqual(tool.localizedName(), tool.displayName())
        self.assertEqual(tool.author(), "MO2 Revamped")
        self.assertTrue(tool.description())
        self.assertTrue(tool.version().isValid())
        self.assertEqual(tool.settings(), [])
        self.assertTrue(tool.enabledByDefault())
        self.assertTrue(tool.tooltip())
        self.assertTrue(tool.icon().isNull())
        parent = QWidget()
        self.addCleanup(parent.deleteLater)
        tool.setParentWidget(parent)
        self.assertEqual(diagnose.name(), "Elden Ring MO2 Reforged UI Diagnose")
        self.assertEqual(diagnose.author(), "MO2 Revamped")
        self.assertTrue(diagnose.description())
        self.assertTrue(diagnose.version().isValid())
        self.assertEqual(diagnose.settings(), [])
        self.assertTrue(diagnose.requirements())
        self.assertEqual(diagnose.shortDescription(diagnose.Conflict), "Another mod's UI images hide ELDEN RING Reforged's")
        tool.setParentWidget(None)
        self.assertEqual(diagnose.shortDescription(diagnose.Missing),
                         "ELDEN RING Reforged's UI images are missing")

    def test_organizer_that_cant_answer(self):
        self.organizer.add_mod("Some mod", ["a.txt"])
        with mock.patch.object(FakeModList, "getMod", return_value=None):
            self.assertEqual(reforged_ui_tool._mod_folders(self.organizer), [])
        with mock.patch.object(FakeModList, "allModsByProfilePriority", side_effect=RuntimeError("closing")):
            self.assertEqual(reforged_ui_tool._mod_folders(self.organizer), [])
        with mock.patch.object(self.organizer, "managedGame", side_effect=RuntimeError("closing")):
            self.assertFalse(reforged_ui_tool._manages_elden_ring(self.organizer))
            self.assertIsNone(reforged_ui_tool._game_directory(self.organizer))

    def test_a_reforged_that_is_turned_off_is_still_found(self):
        reforged_mod(self.organizer, active=False)
        self.assertEqual(self.tool._reforged()[0], "ELDEN RING Reforged")

    def test_the_window_for_an_old_install_a_ready_set_and_a_cancel(self):
        reforged_mod(self.organizer, tools=False)
        with quiet_ui(reforged_ui_tool) as box:
            self.tool.display()
        self.assertEqual(box.shown[0][0], "warning")
        self.organizer.mod_order.clear()
        self.organizer.active.clear()
        root = reforged_mod(self.organizer)
        write_images(root / "menu/hi")
        self.organizer.add_mod("The Convergence", ["menu/hi/00_Solo.tpfbdt"])
        with quiet_ui(reforged_ui_tool, answer=1) as box:
            self.tool.display()
        self.assertIn("The Convergence", box.shown[0][2])
        self.assertEqual([kind for kind, _t, _x in box.shown], ["box"])

    def test_other_games_open_nothing(self):
        self.organizer.managed = None
        with quiet_ui(reforged_ui_tool) as box:
            self.tool.display()
        self.assertEqual(box.shown, [])
        self.assertEqual(self.diagnose.activeProblems(), [])
        self.assertEqual(self.diagnose.fullDescription(self.diagnose.Missing), "")

    def test_an_invalidate_that_fails_is_ignored(self):
        reforged_mod(self.organizer)
        self.diagnose._invalidate = mock.Mock(side_effect=RuntimeError("closing"))
        with quiet_ui(reforged_ui_tool, reforged_ui, answer=0):
            self.tool.display()

    def test_the_guided_fix_opens_the_window(self):
        with mock.patch.object(self.tool, "display") as display:
            self.diagnose.startGuidedFix(self.diagnose.Missing)
            self.diagnose.startGuidedFix(self.diagnose.Conflict)
        display.assert_called_once()
