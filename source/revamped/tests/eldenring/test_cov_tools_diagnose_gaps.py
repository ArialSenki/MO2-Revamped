"""The save tool's process checks, route reload and diagnose helpers when
MO2, Windows or the disk answer badly."""

from __future__ import annotations

from pathlib import Path
from unittest import mock

from PyQt6.QtWidgets import QWidget

from eldenring_mo2_tools import save_isolation

from test_cov_tools_save_routes import ToolCase

Tool = save_isolation.EldenRingMo2SaveIsolation
Diagnose = save_isolation.EldenRingMo2SaveDiagnose


class Processes(ToolCase):
    def launcher(self):
        return [(10, save_isolation._ANTI_CHEAT_LAUNCHER)]

    def test_the_anti_cheat_launcher_in_odd_circumstances(self):
        with mock.patch.object(save_isolation, "_running_processes", return_value=self.launcher()):
            with mock.patch.object(save_isolation, "_process_image_path", return_value=None):
                self.assertTrue(self.tool._game_or_launcher_running())
            with mock.patch.object(save_isolation, "_process_image_path", return_value="C:/x/start_protected_game.exe"):
                with mock.patch.object(self.organizer, "managedGame", side_effect=RuntimeError("closing")):
                    self.assertTrue(self.tool._game_or_launcher_running())
                with mock.patch("os.path.realpath", side_effect=[str(self.organizer.game_dir), ValueError("bad")]):
                    self.assertTrue(self.tool._game_or_launcher_running())
            # another folder's launcher is not this game's
            with mock.patch.object(save_isolation, "_process_image_path", return_value="C:/elsewhere/start_protected_game.exe"):
                self.assertFalse(self.tool._game_or_launcher_running())


class Reload(ToolCase):
    def test_the_route_is_applied_by_a_reload_or_a_restart(self):
        parent = QWidget()
        self.addCleanup(parent.deleteLater)
        self.tool.setParentWidget(parent)
        with mock.patch.object(Tool, "_game_or_launcher_running", return_value=False), \
                mock.patch.object(Diagnose, "_pending_sessions", return_value=[]):
            with mock.patch.object(save_isolation, "QMetaObject") as meta:
                meta.invokeMethod.return_value = True
                self.tool._apply_saved_route()
            with mock.patch.object(save_isolation, "QMetaObject") as meta:
                meta.invokeMethod.side_effect = RuntimeError("no slot")
                self.answers = [True]
                with mock.patch.object(Tool, "_request_mo2_restart") as restart:
                    self.tool._apply_saved_route()
                restart.assert_called_once()
        self.tool.setParentWidget(None)


class DiagnoseHelpers(ToolCase):
    def test_saves_and_recovery_that_cant_be_read(self):
        root = self.steam
        root.mkdir(parents=True, exist_ok=True)
        with mock.patch.object(Path, "iterdir", side_effect=OSError("denied")):
            self.assertFalse(Diagnose._has_saves(root))
            self.assertEqual(Diagnose._account_folders(root), [])
        with mock.patch.object(Path, "resolve", side_effect=OSError("dead link")):
            self.assertIsNone(Diagnose._recovery_folder())
        recovery = Diagnose._recovery_folder()
        recovery.mkdir(parents=True)
        (recovery / "session").mkdir()
        real = Path.iterdir

        def iterdir(path):
            if path == recovery:
                raise OSError("denied")
            return real(path)

        with mock.patch.object(Path, "iterdir", iterdir):
            self.assertEqual(Diagnose._pending_sessions(), [])
            self.assertEqual(Diagnose._set_aside_folders(), [])

    def test_the_active_route_when_the_profile_cant_be_asked(self):
        diagnose = Diagnose(self.tool)
        self.assertTrue(diagnose.init(self.organizer))
        with mock.patch.object(self.organizer, "profile", side_effect=RuntimeError("closing")):
            self.assertIsNone(diagnose._active_route())
        with mock.patch.object(self.organizer, "managedGame", side_effect=RuntimeError("closing")):
            self.assertFalse(diagnose._follow_managed_game())
