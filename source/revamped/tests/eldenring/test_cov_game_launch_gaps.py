"""The launch's remaining branches: each check that stops it, saves that can't
be restored, route problems, a launcher that can't be started, and the
notices after the game closes."""

from __future__ import annotations

import time
from pathlib import Path
from unittest import mock

from basic_games.games.eldenring import launch, recovery

from fake_organizer import FakeModList
from test_cov_game_fakes import FakeTimer, no_game_running, quiet_ui
from test_cov_game_launch import ACCOUNT, AfterTheGame, LaunchBase, SwapLaunch, write_ini

ID = "0123456789abcdef0123456789abcdef"


class Blockers(LaunchBase):
    CHECKS = ("_reforged_online_mod_ready", "_seamless_password_ready", "_convergence_seamless_ready",
              "_regulation_conflict_ready", "_reforged_ui_images_ready", "_file_loader_ready",
              "_save_extension_ready", "_steam_cloud_swap_ready")

    def test_every_check_can_stop_the_launch(self):
        cls = type(self.game)
        for index, name in enumerate(self.CHECKS):
            with self.subTest(name):
                patches = [mock.patch.object(cls, other, return_value=(other != name))
                           for other in self.CHECKS[:index + 1]]
                for patch in patches:
                    patch.start()
                try:
                    self.assertFalse(self.game._check_profile_launch(self.app, None, ""))
                finally:
                    for patch in patches:
                        patch.stop()

    def test_a_mod_that_cant_be_turned_back_off(self):
        def refuse(*_args):
            self.game._mod_turned_on_for_launch = "Reforged"
            return False

        with mock.patch.object(type(self.game), "_check_profile_launch", side_effect=refuse), \
                mock.patch.object(FakeModList, "setActive", side_effect=RuntimeError("closing")), \
                mock.patch.object(launch, "qWarning") as warn:
            self.assertFalse(self.game._prepare_profile_launch(self.app, None, ""))
        self.assertIn("could not turn the mod back off", warn.call_args[0][0])
        self.assertIsNone(self.game._mod_turned_on_for_launch)

    def test_a_failed_launch_that_cant_clear_what_it_set_up(self):
        with mock.patch.object(type(self.game), "_restore_profile_config_environment",
                               side_effect=RuntimeError("odd")), \
                mock.patch.object(launch, "qWarning") as warn:
            self.game._undo_failed_launch(None)
        self.assertIn("could not clear", warn.call_args[0][0])
        # no session of its own: nothing else to put back
        self.game._active_save_quarantine = None
        self.game._undo_failed_launch(None)
        # a session that can't be restored is reported
        self.game._active_save_quarantine = self.appdata / "session"
        with mock.patch.object(type(self.game), "_restore_global_save_quarantine", side_effect=OSError("in use")), \
                mock.patch.object(launch, "qCritical") as critical, \
                mock.patch.object(type(self.game), "_report_displaced_saves") as report:
            self.game._undo_failed_launch(None)
        self.assertIn("need recovery", critical.call_args[0][0])
        report.assert_called_once()

    def test_a_stale_session_that_cant_be_restored_blocks_the_launch(self):
        self.prepare()
        self.game._active_save_quarantine = self.appdata / "session"
        self.game._launch_pending_until = 0.0
        with mock.patch.object(type(self.game), "_restore_global_save_quarantine", side_effect=OSError("in use")):
            result, _shown = self.launch()
        self.assertFalse(result)

    def test_no_profile_just_goes_ahead(self):
        with mock.patch.object(self.organizer, "profile", return_value=None):
            result, _shown = self.launch()
        self.assertTrue(result)

    def test_recovery_that_cant_finish_blocks_the_launch(self):
        self.prepare()
        with mock.patch.object(type(self.game), "_recover_stale_global_save_quarantines", return_value=False), \
                mock.patch.object(type(self.game), "_show_launch_recovery_blocked") as blocked:
            result, _shown = self.launch()
        self.assertFalse(result)
        blocked.assert_called_once()


class Routes(LaunchBase):
    def test_instance_shared_and_named_routes_are_launched(self):
        self.saves_mode("instance_shared", local_saves=True)
        self.prepare()
        result, shown = self.launch()
        self.assertTrue(result, shown)
        self.game._restore_global_save_quarantine(self.game._active_save_quarantine, self.steam)
        self.game._active_save_quarantine = None
        profile_dir = self.organizer.profile_dir
        folder = profile_dir / "save_profiles" / ID
        folder.mkdir(parents=True)
        (profile_dir / "save_profiles" / f"{ID}.json").write_text(f'{{"id": "{ID}", "name": "Run"}}',
                                                                   encoding="utf-8")
        self.saves_mode("profile", local_saves=True, extra=f"profile_save_profile = {ID}\n")
        self.prepare()
        result, shown = self.launch()
        self.assertTrue(result, shown)

    def test_an_isolated_folder_that_is_the_steam_folder_is_refused(self):
        self.prepare()
        real = Path.resolve

        def resolve(path, strict=False):
            if path.name == "EldenRing":
                raise OSError("dead link")
            return real(path, strict=strict)

        with mock.patch.object(self.game.LocalSavegamesClass, "active_save_directory",
                               return_value=self.steam), \
                mock.patch.object(Path, "resolve", resolve):
            result, shown = self.launch()
        self.assertFalse(result)
        self.assertEqual(shown[0][0], "critical")
        self.assertIn("same path", shown[0][2])

    def test_the_game_must_be_confirmed_closed_before_the_saves_are_hidden(self):
        self.prepare()
        cls = type(self.game)
        with quiet_ui(launch, recovery) as box, \
                mock.patch.object(cls, "_elden_ring_process_state", return_value=None), \
                mock.patch.object(launch, "_running_processes", return_value=[]):
            result = self.game._prepare_profile_launch(self.app, None, "")
        self.assertFalse(result)
        self.assertEqual(box.shown[-1][0], "warning")
        self.assertTrue((self.steam / ACCOUNT / "ER0000.sl2").is_file())

    def test_old_logs_are_cleared_before_the_game_when_asked(self):
        self.prepare()
        write_ini(self.organizer.profile_dir / "eldenring_mo2_startup.ini",
                  "[Cleanup]\nclear_overwrite_logs_before_game = true\n")
        (Path(self.organizer.overwritePath()) / "old.log").write_text("x")
        result, shown = self.launch()
        self.assertTrue(result, shown)
        self.assertFalse((Path(self.organizer.overwritePath()) / "old.log").exists())


class SwapGaps(SwapLaunch):
    def test_the_online_save_folder_that_cant_be_made(self):
        with mock.patch.object(type(self.game), "_reforged_online_route", side_effect=OSError("read-only")):
            result, shown = self.launch(self.launcher)
        self.assertFalse(result)
        self.assertEqual(shown[0][0], "critical")
        self.assertIn("read-only", shown[0][2])

    def test_a_launcher_that_didnt_start_and_saves_that_cant_come_back(self):
        with mock.patch.object(type(self.game), "_start_outside_vfs", return_value=False), \
                mock.patch.object(type(self.game), "_restore_global_save_quarantine", side_effect=OSError("in use")), \
                mock.patch.object(launch, "qCritical") as critical:
            result, _shown = self.launch(self.launcher)
        self.assertFalse(result)
        self.assertTrue(any("need recovery" in call[0][0] for call in critical.call_args_list))


class Afterwards(AfterTheGame):
    def test_logs_without_the_lines_say_nothing(self):
        self.game._last_launch_time = time.time() - 5
        self.log.write_text("a quiet run\n")
        self.assertFalse(self.game._warn_if_saves_were_protected())
        with quiet_ui(launch) as box:
            self.game._warn_if_loose_files_were_skipped(False, True)
        self.assertEqual(box.shown, [])
        # the hook skipped, but no mod has game files
        self.log.write_text("Loose asset hook skipped\n")
        self.organizer.active.discard("Loose")
        with quiet_ui(launch) as box:
            self.game._warn_if_loose_files_were_skipped(False, True)
            FakeTimer.run_all()
        self.assertEqual(box.shown, [])
        self.assertFalse(self.game._loose_files_warning_shown)

    def test_a_mod_that_is_off_has_no_game_files_that_matter(self):
        self.organizer.add_mod("Off", ["parts/b.dcx"], active=False)
        self.assertTrue(self.game._active_mods_have_game_files())

    def test_a_notice_that_fails_doesnt_stop_the_saves(self):
        with quiet_ui(recovery):
            session = self.game._hide_existing_global_save_directories()
        with quiet_ui(launch), no_game_running(self.game), \
                mock.patch.object(type(self.game), "_warn_if_saves_were_protected", side_effect=RuntimeError("odd")), \
                mock.patch.object(launch, "_running_processes", return_value=[]):
            self.game._finish_when_game_closes(False, session, False, None, 0.0, True)
        self.assertIsNone(self.game._active_save_quarantine)

    def test_displaced_saves_are_reported_after_the_restore(self):
        with quiet_ui(recovery):
            session = self.game._hide_existing_global_save_directories()
        self.game._kept_aside_saves = [Path("C:/kept")]
        with quiet_ui(launch), no_game_running(self.game), \
                mock.patch.object(launch, "_running_processes", return_value=[]), \
                mock.patch.object(type(self.game), "_report_displaced_saves") as report:
            self.game._finish_when_game_closes(False, session, False, None, 0.0, True)
        report.assert_called_once()

    def test_launcher_notice_of_no_session_and_a_box_that_is_gone(self):
        self.game._update_launcher_notice(None, False, True, [])
        with quiet_ui(recovery):
            session = self.game._hide_existing_global_save_directories()
        self.game._launcher_open_since = None
        with quiet_ui(launch), no_game_running(self.game, "start_protected_game.exe"):
            self.game._update_launcher_notice(session, False, True, [])
        self.assertIsNotNone(self.game._launcher_open_since)
        box = mock.Mock()
        box.close.side_effect = RuntimeError("deleted")
        self.game._launcher_notice = box
        self.game._close_launcher_notice()
        self.assertIsNone(self.game._launcher_notice)


class RotationGaps(LaunchBase):
    def test_a_missing_middle_log_and_a_temporary_that_stays(self):
        from test_cov_game_launch import BridgeLogRotation

        with __import__("test_cov_game_fakes").private_temp() as temp:
            (temp / "TestBridge.log").write_text("run 3")
            (temp / "TestBridge.previous.log").write_text("run 2")
            BridgeLogRotation.rotate("TestBridge", 3)
            self.assertEqual((temp / "TestBridge.previous-2.log").read_text(), "run 2")
            self.assertFalse((temp / "TestBridge.previous-3.log").exists())
            (temp / "TestBridge.log").write_text("run 4")
            with mock.patch.object(Path, "unlink", side_effect=OSError("in use")):
                BridgeLogRotation.rotate("TestBridge", 3)
