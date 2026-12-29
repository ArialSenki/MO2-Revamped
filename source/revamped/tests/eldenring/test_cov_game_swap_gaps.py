"""The route swap's remaining branches: Steam's saves kept in place with no
route, folders of saves with sub-folders, a swap cut short with a held file,
a changed file that was recovered from an earlier session."""

from __future__ import annotations

import os
import time
import unittest
from pathlib import Path
from unittest import mock

from basic_games.games.eldenring import recovery

from fake_organizer import FakeModList
from test_cov_game_fakes import quiet_ui
from test_cov_game_recovery import ACCOUNT, Base


class SwapGaps(Base):
    def setUp(self):
        super().setUp()
        self.route = self.organizer.profile_dir / "saves"
        (self.route / ACCOUNT).mkdir(parents=True)
        (self.route / ACCOUNT / "ER0000.sl2").write_bytes(b"route")

    def test_steam_saves_stay_visible_when_there_is_no_route_yet(self):
        missing = self.organizer.profile_dir / "empty route"
        with quiet_ui(recovery):
            session = self.game._hide_existing_global_save_directories(missing, True)
        self.assertTrue((self.steam / ACCOUNT / "ER0000.sl2").is_file())
        self.assertTrue(self.game._restore_global_save_quarantine(session, self.steam))
        self.assertEqual((self.steam / ACCOUNT / "ER0000.sl2").read_bytes(), b"steam")

    def test_the_copies_in_place_when_the_folder_cant_be_listed(self):
        session = self.session(None, folders=())
        with mock.patch.object(Path, "iterdir", side_effect=OSError("denied")):
            self.game._clear_steam_saves_in_place(session, {"steam_saves_in_place": [f"{ACCOUNT}/ER0000.sl2"]},
                                                  self.steam)

    def test_played_folders_with_sub_folders_and_changed_files_of_an_earlier_session(self):
        with quiet_ui(recovery):
            session = self.game._hide_existing_global_save_directories(self.route)
        (self.steam / ACCOUNT / "nested").mkdir()
        (self.steam / ACCOUNT / "nested" / "x.sl2").write_bytes(b"deep")
        (self.steam / ACCOUNT / "ER0000.sl2").write_bytes(b"played")
        self.game._recovering_earlier_session = True
        self.game._restore_global_save_quarantine(session, self.steam)
        self.assertEqual((self.route / ACCOUNT / "nested" / "x.sl2").read_bytes(), b"deep")
        self.assertTrue(self.game._returned_saves)

    def test_cut_swap_with_a_held_file_and_a_steam_file_in_the_way(self):
        session = self.session({
            "global_save_root": str(self.steam), "directories": [{"name": ACCOUNT}],
            "swap": {"route": str(self.route), "complete": False, "steam_files_held": True,
                     "steam_root_files": ["loose.txt"]}})
        held = session / self.game.SwapRootFilesDirectoryName
        held.mkdir()
        (held / "loose.txt").write_text("steam's")
        (self.route / "same.txt").write_text("route")
        (self.steam / "same.txt").write_text("route")
        (self.steam / "loose.txt").write_text("changed by the game")
        self.assertFalse(self.game._restore_global_save_quarantine(session, self.steam))
        self.assertFalse((self.steam / "same.txt").exists())
        self.assertEqual((self.steam / "loose.txt").read_text(), "steam's")

    def test_a_retry_finds_another_file_where_steams_goes(self):
        session = self.session({
            "global_save_root": str(self.steam), "directories": [{"name": ACCOUNT}],
            "swap": {"route": str(self.route), "complete": True, "steam_files_held": True,
                     "restored_root_files": ["loose.txt"]}})
        held = session / self.game.SwapRootFilesDirectoryName
        held.mkdir()
        (held / "loose.txt").write_text("steam's")
        (self.steam / "loose.txt").write_text("written meanwhile")
        self.game._restore_global_save_quarantine(session, self.steam)
        self.assertEqual((self.steam / "loose.txt").read_text(), "steam's")
        kept = session / self.game.UnroutedSaveDirectoryName
        self.assertEqual([p.read_text() for p in kept.rglob("loose.txt")], ["written meanwhile"])

    def test_long_save_copy_and_failed_retry(self):
        source = self.route / ACCOUNT / "ER0000.sl2"
        target = source.with_name("x" * 230 + ".sl2")
        self.game._copy_whole(source, target)
        self.assertIn(target.name, os.listdir(target.parent))
        with self.assertRaises(OSError):
            self.game._copy_whole(source.with_name("absent"), source)
        self.assertEqual(source.read_bytes(), b"route")
        self.assertFalse(any(p.name.endswith(".swap-tmp") for p in source.parent.iterdir()))

    def test_file_comparison_that_cant_read(self):
        folder = self.appdata
        (folder / "a").write_bytes(b"abc")
        (folder / "b").write_bytes(b"abcdef")
        with mock.patch.object(Path, "open", side_effect=OSError("denied")):
            self.assertFalse(self.game._file_is_held_by(folder / "a", folder / "b"))

    def test_a_route_newer_file_kept_twice_gets_a_name_of_its_own(self):
        with quiet_ui(recovery):
            session = self.game._hide_existing_global_save_directories(self.route)
        played = self.steam / ACCOUNT / "ER0000.sl2"
        played.write_bytes(b"played 1")
        os.utime(played, (1000, 1000))
        (self.route / ACCOUNT / "ER0000.sl2").write_bytes(b"route newer 1")
        self.game._restore_global_save_quarantine(session, self.steam)
        # a second round: another newer file of the same name, other content
        with quiet_ui(recovery):
            session = self.game._hide_existing_global_save_directories(self.route)
        played = self.steam / ACCOUNT / "ER0000.sl2"
        played.write_bytes(b"played 2")
        os.utime(played, (1000, 1000))
        (self.route / ACCOUNT / "ER0000.sl2").write_bytes(b"route newer 2")
        root = session / self.game.UnroutedSaveDirectoryName / "route-newer" / ACCOUNT
        root.mkdir(parents=True)
        (root / "ER0000.sl2").write_bytes(b"something else")
        self.game._restore_global_save_quarantine(session, self.steam)
        kept = sorted(p.name for p in (session / self.game.UnroutedSaveDirectoryName / "route-newer" / ACCOUNT).iterdir())
        # the one already there is not overwritten: the newer file got a name of its own
        self.assertEqual(len(kept), 2)
        self.assertEqual(len(self.game._kept_aside_saves), 2)

    def test_mod_folders_skip_mods_the_list_cant_give(self):
        self.organizer.add_mod("Real", ["a.txt"])
        with mock.patch.object(FakeModList, "getMod", return_value=None):
            self.assertEqual(self.game._mod_folders(), [])
        with mock.patch.object(FakeModList, "allModsByProfilePriority", side_effect=RuntimeError("closing")):
            self.assertEqual(self.game._mod_folders(), [])
