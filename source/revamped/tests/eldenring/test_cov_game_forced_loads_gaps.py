"""The forced loads' remaining branches: the bridge and me3 DLLs when they are
there, root DLLs the native profile also lists, links and folders that can't
be read, and MO2's file lists answering oddly."""

from __future__ import annotations

import os
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from basic_games.games.eldenring import forced_loads

from fake_organizer import FakeModList, FakeOrganizer, appdata_folder, game_for
from test_cov_game_fakes import approve_native_dlls
from test_cov_game_native import HEADER, names


class Base(unittest.TestCase):
    def setUp(self):
        appdata_folder()
        self.organizer = FakeOrganizer()
        self.games = Path(tempfile.mkdtemp(prefix="er-games-"))

    def with_games(self):
        stack = [mock.patch.object(forced_loads, "GAMES_DIR", self.games),
                 mock.patch("basic_games.games.eldenring.environment.GAMES_DIR", self.games)]
        for patch in stack:
            patch.start()
            self.addCleanup(patch.stop)


class BridgeAndCompat(Base):
    def library_names(self, game):
        return [Path(load.library()).name for load in game.executableForcedLoads()]

    def test_no_mods_but_the_compat_library(self):
        (self.games / "eldenring_mo2_me3_compat.dll").write_bytes(b"MZ")
        self.with_games()
        game = game_for(self.organizer)
        self.organizer.write_profile_ini("[Startup]\nskip_intro_logos = false\n")
        self.assertEqual(self.library_names(game), ["eldenring_mo2_me3_compat.dll"])

    def test_bridge_for_startup_options_and_for_mods(self):
        for name in ("eldenring_mo2_bridge.dll", "eldenring_mo2_me3_compat.dll"):
            (self.games / name).write_bytes(b"MZ")
        self.with_games()
        game = game_for(self.organizer)
        self.organizer.write_profile_ini("[Startup]\nstart_minimized = true\n")
        self.assertIn("eldenring_mo2_bridge.dll", self.library_names(game))
        self.organizer.add_mod("A", ["DLLs/a.dll"])
        approve_native_dlls(game)
        loads = self.library_names(game)
        self.assertEqual(loads[0], "eldenring_mo2_me3_compat.dll")
        self.assertIn("eldenring_mo2_bridge.dll", loads)
        self.assertIn("a.dll", loads)


class RootDllsInTheProfile(Base):
    def test_a_root_dll_the_profile_lists_loads_once_and_a_switched_off_one_never(self):
        self.organizer.add_mod("Proxy", ["dinput8.dll", "helper.dll", "other.dll"])
        self.organizer.write_profile_ini(
            HEADER + "native_1 = helper.dll\nmod_1 = Proxy\n"
            "native_2 = other.dll\nmod_2 = Proxy\nenabled_2 = false\n")
        game = approve_native_dlls(game_for(self.organizer))
        loads = names(game.executableForcedLoads())
        self.assertEqual(loads.count("helper.dll"), 1)
        self.assertNotIn("other.dll", loads)
        self.assertIn("dinput8.dll", loads)


class Fakes(Base):
    def game(self):
        return game_for(self.organizer)


class RootLayout(Fakes):
    def test_a_mod_the_list_cant_give(self):
        self.organizer.add_mod("A", ["proxy.dll"])
        game = self.game()
        with mock.patch.object(FakeModList, "getMod", return_value=None):
            self.assertEqual(game._active_root_layout_dlls(["A"]), [])

    def test_a_file_two_mods_both_win_is_taken_once(self):
        self.organizer.add_mod("Low", ["proxy.dll"])
        self.organizer.add_mod("High", ["proxy.dll"])
        game = self.game()
        with mock.patch.object(self.organizer, "getFileOrigins", return_value=["Low", "High"]):
            found = game._active_root_layout_dlls(["Low", "High"])
        self.assertEqual([item[0] for item in found], ["Low"])

    def test_files_that_cant_be_resolved_or_are_not_files(self):
        self.organizer.add_mod("A", ["proxy.dll"])
        game = self.game()
        real = Path.resolve

        def resolve(path, strict=False):
            if strict and path.name == "proxy.dll":
                raise OSError("dead link")
            return real(path, strict=strict)

        with mock.patch.object(Path, "resolve", resolve), mock.patch.object(forced_loads, "qCritical") as critical:
            self.assertEqual(game._active_root_layout_dlls(["A"]), [])
        self.assertIn("cannot access root DLL", critical.call_args[0][0])
        folder = self.organizer.mods / "A"
        with mock.patch.object(Path, "resolve", lambda path, strict=False: folder):
            self.assertEqual(game._active_root_layout_dlls(["A"]), [])


    def test_two_names_of_one_file_load_it_once(self):
        self.organizer.add_mod("A", ["proxy.dll"])
        self.organizer.add_mod("B", ["second.dll"])
        link = self.organizer.mods / "B" / "second.dll"
        link.unlink()
        try:
            os.symlink(self.organizer.mods / "A" / "proxy.dll", link)
        except OSError:
            self.skipTest("symbolic links need developer mode here")
        found = self.game()._active_root_layout_dlls(["A", "B"])
        self.assertEqual([(item[0], item[1]) for item in found], [("A", "proxy.dll")])


class NativeDlls(Fakes):
    def dlls(self, listing, origins=None, **patches):
        game = self.game()
        with mock.patch.object(self.organizer, "findFiles",
                               side_effect=lambda directory, _pattern: listing if directory == "DLLs" else []):
            if origins is not None:
                with mock.patch.object(self.organizer, "getFileOrigins", origins):
                    return game._active_native_dlls()
            return game._active_native_dlls()

    def test_the_same_file_listed_twice_is_taken_once(self):
        self.organizer.add_mod("A", ["DLLs/a.dll"])
        self.assertEqual(len(self.dlls(["a.dll", "A.DLL"])), 1)

    def test_origins_that_cant_be_asked_or_are_not_active(self):
        self.organizer.add_mod("A", ["DLLs/a.dll"])
        with mock.patch.object(forced_loads, "qCritical") as critical:
            self.assertEqual(self.dlls(["a.dll"], origins=mock.Mock(side_effect=RuntimeError("busy"))), [])
        self.assertIn("could not resolve the winning mod", critical.call_args[0][0])
        self.assertEqual(self.dlls(["a.dll"], origins=mock.Mock(return_value=["Gone"])), [])

    def test_a_winner_the_list_cant_give(self):
        self.organizer.add_mod("A", ["DLLs/a.dll"])
        game = self.game()
        with mock.patch.object(self.organizer, "findFiles",
                               side_effect=lambda d, p: ["a.dll"] if d == "DLLs" else []), \
                mock.patch.object(FakeModList, "getMod", return_value=None):
            self.assertEqual(game._active_native_dlls(), [])

    def test_files_that_cant_be_resolved_that_are_folders_or_that_repeat(self):
        root = self.organizer.add_mod("A", ["DLLs/a.dll", "DLLs/b.dll"])
        game = self.game()
        real = Path.resolve

        def broken(path, strict=False):
            if strict and path.name == "a.dll":
                raise OSError("dead link")
            return real(path, strict=strict)

        listing = lambda d, p: ["a.dll"] if d == "DLLs" else []  # noqa: E731
        with mock.patch.object(self.organizer, "findFiles", side_effect=listing), \
                mock.patch.object(Path, "resolve", broken), mock.patch.object(forced_loads, "qCritical") as critical:
            self.assertEqual(game._active_native_dlls(), [])
        self.assertIn("cannot access", critical.call_args[0][0])
        with mock.patch.object(self.organizer, "findFiles", side_effect=listing), \
                mock.patch.object(Path, "resolve", lambda path, strict=False: root / "DLLs"):
            self.assertEqual(game._active_native_dlls(), [])
        # two game paths that are one file on disk
        one = root / "DLLs" / "b.dll"
        both = lambda d, p: ["a.dll"] if d == "DLLs" else (["a.dll"] if d == "natives" else [])  # noqa: E731

        def same(path, strict=False):
            return one if path.name == "a.dll" else real(path, strict=strict)

        with mock.patch.object(self.organizer, "findFiles", side_effect=both), \
                mock.patch.object(self.organizer, "getFileOrigins", return_value=["A"]), mock.patch.object(Path, "resolve", same):
            self.assertEqual(game._active_native_dlls(), [one])


class Links(unittest.TestCase):
    def test_a_link_that_cant_be_looked_at_is_left_out_and_reported(self):
        folder = Path(tempfile.mkdtemp(prefix="er-links-"))
        (folder / "dir").mkdir()
        (folder / "dir" / "inner.txt").write_text("x")
        (folder / "file.txt").write_text("x")
        (folder / "odd.txt").write_text("x")
        (folder / "oddir").mkdir()
        (folder / "linked.txt").write_text("x")
        real = os.lstat
        raised = {"OSError": OSError("denied"), "AttributeError": None}

        def lstat(path, *args, **kwargs):
            name = os.path.basename(str(path))
            if name == "dir":
                raise raised["OSError"]
            if name == "file.txt":
                raise raised["OSError"]
            if name in ("odd.txt", "oddir"):
                return SimpleNamespace()  # no st_file_attributes: not Windows
            if name == "linked.txt":
                tag = sorted(forced_loads._LINK_REPARSE_TAGS)[0]
                return SimpleNamespace(st_file_attributes=0x400, st_reparse_tag=tag)
            return real(path, *args, **kwargs)

        unread: list = []
        with mock.patch.object(forced_loads.os, "lstat", lstat):
            found = list(forced_loads.EldenRingMo2Game._files_without_links(folder, unread)) \
                if hasattr(forced_loads, "EldenRingMo2Game") else []
        if not found and not hasattr(forced_loads, "EldenRingMo2Game"):
            from basic_games.games import game_eldenring_mo2 as module

            with mock.patch.object(forced_loads.os, "lstat", lstat):
                found = list(module.EldenRingMo2Game._files_without_links(folder, unread))
        self.assertEqual(found, [])
        self.assertEqual(len(unread), 2)

    def test_stale_files_of_the_copy_that_cant_be_removed(self):
        from basic_games.games import game_eldenring_mo2 as module

        target = Path(tempfile.mkdtemp(prefix="er-copy-")) / "SeamlessCoop"
        (target / "sub").mkdir(parents=True)
        (target / "old.txt").write_text("x")
        (target / "sub" / "old2.txt").write_text("x")
        listing = module.EldenRingMo2Game._seamless_copy_list(target)
        listing.write_text("old.txt\nsub/old2.txt\n", encoding="utf-8")
        with mock.patch.object(Path, "unlink", side_effect=OSError("in use")):
            module.EldenRingMo2Game._prune_seamless_copy(target, set())
        self.assertTrue((target / "old.txt").exists())
        self.assertIn("old.txt", listing.read_text(encoding="utf-8"))
        real_rmdir = Path.rmdir

        def rmdir(path):
            if path.name == "sub":
                raise OSError("not empty")
            return real_rmdir(path)

        with mock.patch.object(Path, "rmdir", rmdir):
            module.EldenRingMo2Game._prune_seamless_copy(target, set())
        self.assertFalse((target / "sub" / "old2.txt").exists())
        self.assertTrue((target / "sub").exists())

    def test_a_copy_that_leaves_the_dll_out_is_an_error(self):
        appdata_folder()
        organizer = FakeOrganizer()
        organizer.add_mod("Seamless", ["SeamlessCoop/ersc.dll"])
        organizer.add_mod("Convergence", ["me3/convergence.me3"])
        game = game_for(organizer)
        seamless = organizer.mods / "Seamless" / "SeamlessCoop" / "ersc.dll"
        with mock.patch("shutil.copy2"), self.assertRaises(OSError):
            game._convergence_seamless_copy(seamless, "cnvco2")
