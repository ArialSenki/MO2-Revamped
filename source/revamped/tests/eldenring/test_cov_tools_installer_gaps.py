"""The archive installer's small remaining branches: non-ASCII log lines, the
Reforged UI images when MO2 can't say where the game is or the tool fails,
and a manager that can't answer."""

from __future__ import annotations

from pathlib import Path
from unittest import mock

from basic_games.games.eldenring import reforged_ui
from eldenring_mo2_archive_installer import installer as installer_module
from eldenring_mo2_archive_installer.installer import EldenRingArchiveInstaller as Installer

from fake_organizer import game_for
from test_reforged_ui import UiCase, quiet_ui, reforged_mod


class Gaps(UiCase):
    def setUp(self):
        super().setUp()
        self.game = game_for(self.organizer)
        self.installer = Installer()
        self.assertTrue(self.installer.init(self.organizer))

    def test_a_log_line_with_accents_goes_through_logging(self):
        with self.assertLogs("mo2revamped", level="INFO") as logs:
            installer_module.qInfo("Carpeta Música de José")
        self.assertIn("Música", logs.output[0])
        installer_module.qInfo("plain text")

    def test_images_when_the_game_folder_is_unknown_or_the_tool_fails(self):
        root = reforged_mod(self.organizer)
        with mock.patch.object(self.organizer, "managedGame", side_effect=RuntimeError("closing")), \
                mock.patch.object(self.installer, "_parentWidget", return_value=None), \
                mock.patch.object(reforged_ui, "create_images") as create, quiet_ui(reforged_ui):
            self.installer._create_reforged_ui_images("ELDEN RING Reforged", str(root))
        self.assertIsNone(create.call_args[0][3])
        with mock.patch.object(self.installer, "_parentWidget", return_value=None), \
                mock.patch.object(reforged_ui, "create_images", side_effect=RuntimeError("boom")), \
                mock.patch.object(installer_module, "qCritical") as critical:
            self.installer._create_reforged_ui_images("ELDEN RING Reforged", str(root))
        self.assertIn("could not make", critical.call_args[0][0])

    def test_a_manager_that_cant_answer_is_not_nightreign(self):
        with mock.patch.object(self.organizer, "managedGame", side_effect=RuntimeError("closing")):
            self.assertFalse(self.installer._nightreign_active())
