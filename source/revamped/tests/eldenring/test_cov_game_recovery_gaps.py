"""The save recovery's remaining branches: paths that can't be resolved,
sessions and records that can't be read, a recovery folder that can't be
removed, and a failed rollback."""

from __future__ import annotations

import importlib.util
import json
import os
import sys
import unittest
from pathlib import Path
from unittest import mock

from basic_games.games.eldenring import recovery

from test_cov_game_fakes import no_game_running, quiet_ui
from test_cov_game_recovery import ACCOUNT, Base

PathClass = type(Path())


class Unresolvable(PathClass):
    """A path that Windows can't resolve (a dead link, a loop)."""

    def resolve(self, strict=False):
        raise OSError("can't resolve")


class Roots(Base):
    def test_install_root_and_identity_when_paths_cant_be_resolved(self):
        bad = mock.Mock()
        bad.resolve.side_effect = OSError("denied")
        with mock.patch.object(recovery, "GAMES_DIR", bad):
            self.assertEqual(self.game._install_root(), Path(self.organizer.basePath()))
        with mock.patch.object(type(self.game), "_install_root", return_value=Unresolvable(self.organizer.base)):
            self.assertTrue(self.game._save_quarantine_root().name)

    def test_steam_folder_on_another_drive(self):
        steam = self.steam

        class Saves:
            def absolutePath(inner):
                return str(steam)

        # The test temp folder may itself be on D:.
        drive = "E:" if steam.parent.resolve().drive.casefold() == "d:" else "D:"
        other = Path(f"{drive}/elsewhere/EldenRing")
        fake = mock.Mock()
        fake.parent = self.steam.parent
        fake.resolve.return_value = other
        with mock.patch.object(type(self.game), "savesDirectory", lambda game: Saves()), \
                mock.patch.object(recovery, "Path", lambda *a: fake):
            parent = self.game._save_quarantine_parent()
        self.assertEqual(parent, other.parent / self.game.SaveRecoveryDirectoryName)
        fake.resolve.side_effect = OSError("denied")
        with mock.patch.object(type(self.game), "savesDirectory", lambda game: Saves()), \
                mock.patch.object(recovery, "Path", lambda *a: fake):
            parent = self.game._save_quarantine_parent()
        self.assertEqual(parent, self.steam.parent / self.game.SaveRecoveryDirectoryName)


class WithoutMsvcrt(Base):
    def test_the_module_loads_and_then_claims_sessions_without_a_lock(self):
        # a copy of the module, imported where msvcrt can't be
        name = "basic_games.games.eldenring._recovery_without_msvcrt"
        spec = importlib.util.spec_from_file_location(name, recovery.__file__)
        module = importlib.util.module_from_spec(spec)
        with mock.patch.dict(sys.modules, {"msvcrt": None, name: module}):
            spec.loader.exec_module(module)
        self.assertIsNone(module.msvcrt)
        self.assertIsNotNone(recovery.msvcrt)
        session = self.session()
        self.assertTrue(module.SaveRecoveryMixin._claim_save_quarantine(self.game, session))
        self.assertEqual(self.game._session_locks, {})
        self.assertFalse((session / self.game.SaveRecoveryLockName).exists())


class Sessions(Base):
    def test_foreign_session_without_a_record(self):
        gone = self.appdata / "no-session"
        with mock.patch.object(type(self.game), "_foreign_pending_sessions", return_value=[gone]):
            self.assertEqual(self.game._stale_foreign_sessions(), [])

    def test_lock_that_cant_be_released(self):
        session = self.session({"global_save_root": str(self.steam), "directories": [{"name": ACCOUNT}]})
        self.assertTrue(self.game._claim_save_quarantine(session))
        key = os.path.normcase(str(session))
        stream = self.game._session_locks[key]
        with mock.patch.object(recovery.msvcrt, "locking", side_effect=OSError("not held")):
            self.game._release_save_quarantine(session)
        self.assertTrue(stream.closed)
        # the lock file itself can't be removed: still open elsewhere
        with mock.patch.object(Path, "unlink", side_effect=OSError("in use")):
            self.game._release_save_quarantine(session)

    def test_record_with_a_root_that_cant_be_compared(self):
        session = self.session({"global_save_root": "bad-path", "directories": []}, folders=())
        with mock.patch("os.path.abspath", side_effect=ValueError("embedded null")), self.assertRaises(OSError):
            self.game._restore_global_save_quarantine(session, self.steam)

    def test_emptied_folder_that_cant_be_removed(self):
        session = self.session({"global_save_root": str(self.steam), "directories": []}, folders=())
        real = Path.rmdir

        def rmdir(path):
            if path == session:
                raise OSError("still open elsewhere")
            return real(path)

        with mock.patch.object(Path, "rmdir", rmdir), mock.patch.object(recovery, "qWarning") as warn:
            self.assertTrue(self.game._restore_global_save_quarantine(session, self.steam))
        self.assertIn("could not be removed", warn.call_args[0][0])

    def test_parents_that_stay(self):
        session = self.session({"global_save_root": str(self.steam), "directories": []}, folders=())
        real = Path.rmdir

        def rmdir(path):
            if path == session.parent:
                raise OSError("not empty")
            return real(path)

        with mock.patch.object(Path, "rmdir", rmdir):
            self.assertTrue(self.game._restore_global_save_quarantine(session, self.steam))

    def test_recovery_folder_that_cant_be_read(self):
        root = self.game._save_quarantine_root()
        root.mkdir(parents=True, exist_ok=True)
        real = Path.iterdir

        def iterdir(path):
            if path == root:
                raise OSError("denied")
            return real(path)

        with mock.patch.object(Path, "iterdir", iterdir), mock.patch.object(recovery, "qCritical") as critical, \
                no_game_running(self.game):
            self.assertFalse(self.game._recover_stale_global_save_quarantines())
        self.assertIn("could not be read", critical.call_args[0][0])

    def test_restore_leaving_unrouted_output_says_so(self):
        self.session({"global_save_root": str(self.steam), "directories": []}, folders=())
        with mock.patch.object(type(self.game), "_restore_global_save_quarantine", return_value=False), \
                mock.patch.object(recovery, "qInfo") as info, no_game_running(self.game), quiet_ui(recovery):
            self.game._recover_stale_global_save_quarantines()
        self.assertTrue(any("unrouted output remains" in c[0][0] for c in info.call_args_list))


class ForeignOwners(Base):
    def test_an_owner_that_windows_refuses_to_check_counts_as_gone(self):
        owner = self.appdata / "locked-install"
        session = self.game._save_quarantine_root().parent / ("b" * 24) / "s"
        (session / ACCOUNT).mkdir(parents=True)
        (session / "session.json").write_text(
            json.dumps({"global_save_root": str(self.steam), "install_root": str(owner)}),
            encoding="utf-8",
        )
        real = Path.is_dir

        def is_dir(path):
            if path == owner:
                raise PermissionError(13, "denied", str(path))
            return real(path)

        with mock.patch.object(Path, "is_dir", is_dir):
            # nothing else could put these saves back: no wait for that install
            self.assertEqual(self.game._orphaned_sessions(), [session])
            self.assertEqual(self.game._foreign_pending_sessions(), [])


class Processes(Base):
    def test_anti_cheat_launcher_with_an_odd_game_folder_or_image(self):
        processes = [(10, self.game.AntiCheatLauncher)]
        with mock.patch.object(recovery, "_process_image_path", return_value="C:/Games/start_protected_game.exe"):
            with mock.patch.object(type(self.game), "gameDirectory", side_effect=RuntimeError("no game")):
                self.assertEqual(self.game._open_launcher(processes), self.game.AntiCheatLauncher)
            with mock.patch("os.path.realpath", side_effect=[str(self.organizer.game_dir), ValueError("bad")]):
                self.assertEqual(self.game._open_launcher(processes), self.game.AntiCheatLauncher)


class LaunchFailure(Base):
    def test_watch_of_another_session_and_a_running_game(self):
        with quiet_ui(recovery):
            session = self.game._hide_existing_global_save_directories()
        cls = type(self.game)
        # not this process's session: nothing to do
        self.game._restore_quarantine_if_launch_failed(self.appdata / "other", self.steam)
        self.assertEqual(self.game._active_save_quarantine, session)
        with mock.patch.object(cls, "_elden_ring_process_state", return_value=True):
            self.game._restore_quarantine_if_launch_failed(session, self.steam)
        self.assertEqual(self.game._active_save_quarantine, session)

    def test_a_rollback_that_fails_too(self):
        real = os.replace

        def replace(source, target):
            if Path(source).name == ACCOUNT:
                raise PermissionError("in use")
            return real(source, target)

        with quiet_ui(recovery), no_game_running(self.game), \
                mock.patch.object(recovery.os, "replace", replace), \
                mock.patch.object(type(self.game), "_restore_global_save_quarantine", side_effect=OSError("stuck")), \
                mock.patch.object(recovery, "qCritical") as critical, self.assertRaises(OSError):
            self.game._hide_existing_global_save_directories()
        self.assertIn("recovery is required", critical.call_args[0][0])
