"""The mod data checker's last branches: statuses MO2's own checker gives that
the Elden Ring one passes on, wrappers that cannot be merged, a Reforged
release laid out outside a preview, and DLL moves the tree refuses."""

from __future__ import annotations

import sys
import unittest
from unittest import mock

from basic_games.basic_features.basic_mod_data_checker import BasicModDataChecker
from basic_games.games import game_eldenring_mo2 as er

from fake_organizer import FakeOrganizer, appdata_folder
from harness import make_tree
from test_cov_game_checker import tree_paths


class RefusingMoves:
    """A file tree that passes everything on to the real one but refuses to
    move the entries named in ``refuse`` (the way a tree does when a file of
    that name is already at the destination)."""

    def __init__(self, tree, refuse):
        self._tree = tree
        self._refuse = {name.casefold() for name in refuse}

    def move(self, entry, path, *args):
        if entry.name().casefold() in self._refuse:
            return False
        return self._tree.move(entry, path, *args)

    def __iter__(self):
        return iter(self._tree)

    def __len__(self):
        return len(self._tree)

    def __getattr__(self, name):
        return getattr(self._tree, name)


class FakeEntry:
    def __init__(self, name, children=None):
        self._name = name
        self._children = children

    def name(self):
        return self._name

    def isDir(self):
        return self._children is not None

    def __iter__(self):
        return iter(self._children or [])


class Base(unittest.TestCase):
    def setUp(self):
        appdata_folder()
        self.organizer = FakeOrganizer()
        self.checker = er.EldenRingModDataChecker(self.organizer, "Elden Ring MO2 Support")
        self.checker.previewing = True

    def standard(self, paths, refuse=()):
        tree = RefusingMoves(make_tree(list(paths)), refuse) if refuse else make_tree(list(paths))
        self.checker.normalize_standard_layout(tree)
        return tree


class Statuses(Base):
    def test_a_status_other_than_invalid_is_passed_on(self):
        with mock.patch.object(BasicModDataChecker, "dataLooksValid", return_value=self.checker.FIXABLE):
            self.assertIs(self.checker.dataLooksValid(make_tree(["notes/readme.txt"])), self.checker.FIXABLE)

    def test_a_payload_in_a_folder_kept_whole_is_fixable(self):
        with mock.patch.object(BasicModDataChecker, "dataLooksValid", return_value=self.checker.INVALID), \
             mock.patch.object(er.EldenRingModDataChecker, "_is_package_wrapper", return_value=False):
            self.assertIs(self.checker.dataLooksValid(make_tree(["Wrap/parts/a.dcx"])), self.checker.FIXABLE)


class Unwrapping(Base):
    def test_a_mod_folder_with_only_notes_is_left_alone(self):
        tree = make_tree(["mod/readme.txt"])
        self.checker._unwrap_mod_engine_paths(tree)
        self.assertEqual(tree_paths(tree), ["mod/readme.txt"])

    def test_a_destination_that_clashes_with_itself_does_not_merge(self):
        destination = [FakeEntry("a"), FakeEntry("A", [])]
        self.assertFalse(self.checker._package_folders_merge_without_conflicts(destination, []))


class Reforged(Base):
    PATHS = ["R/internals/modengine/dll/reforged.dll", "R/mod/regulation.bin", "R/readme.bat"]

    def test_the_layout_is_logged_outside_a_preview(self):
        self.checker.previewing = False
        with mock.patch.object(sys.modules[er.EldenRingModDataChecker.__module__], "qInfo") as log:
            self.assertTrue(self.checker._reshape_reforged_layout(make_tree(self.PATHS)))
        self.assertIn("laid out ELDEN RING Reforged", log.call_args.args[0])


class Wrappers(Base):
    def test_wrappers_beyond_the_depth_limit_stay(self):
        limit = self.checker._archive_wrapper_depth_limit
        path = "/".join(f"w{i}" for i in range(limit + 1)) + "/a.dcx"
        result = tree_paths(self.checker.normalize_preserved_layout(make_tree([path])))
        self.assertEqual(result, [f"w{limit}/a.dcx"])

    def test_a_legacy_dll_folder_is_a_wrapped_payload(self):
        self.assertTrue(self.checker._has_wrapped_payload(make_tree(["mods/x.dll"])))
        self.assertFalse(self.checker._has_wrapped_payload(make_tree(["mods/readme.txt"])))

    def test_move_patterns_send_files_where_they_say(self):
        from basic_games.basic_features.basic_mod_data_checker import RegexPatterns
        from basic_games.basic_features import GlobPatterns

        patterns = GlobPatterns(move={"*.xyz": "stuff/"})
        self.checker._file_patterns = patterns
        self.checker._regex_patterns = RegexPatterns(patterns)
        tree = make_tree(["a.xyz", "b.txt"])
        self.assertEqual(tree_paths(self.checker._fix_basic_patterns(tree)), ["b.txt", "stuff/a.xyz"])


class Dlls(Base):
    def paths(self, tree):
        return tree_paths(tree._tree if isinstance(tree, RefusingMoves) else tree)

    def test_two_dlls_of_one_name_in_folders_that_map_to_one_place(self):
        tree = make_tree(["DLLs/sub/x.dll", "sub/x.dll"])
        self.checker._move_standard_dlls_and_ini(tree)
        self.assertEqual(tree_paths(tree), ["DLLs/sub/_duplicate_2/x.dll", "DLLs/sub/x.dll"])

    def test_the_same_name_from_a_folder_called_like_a_conflict_folder(self):
        tree = self.standard(["x.dll", "_archive_conflicts/1/x.dll", "_archive_conflicts/2/x.dll"])
        self.assertEqual(sum(1 for p in self.paths(tree) if p.endswith("x.dll")), 3)

    def test_a_companion_folder_whose_dlls_part_ways_stays(self):
        tree = make_tree(["mod/a.dll", "mod/x.dll", "other/x.dll", "mod/icons/i.png"])
        self.checker._move_standard_dlls_and_ini(tree)
        self.assertIn("mod/icons/i.png", tree_paths(tree))

    def test_assets_of_dlls_that_part_ways_stay(self):
        tree = self.standard(["natives/Mod/x.dll", "natives/Mod/y.dll", "other/x.dll", "natives/Mod/assets/a.png"])
        self.assertTrue(any(p.endswith("a.png") for p in self.paths(tree)))

    def test_assets_with_no_place_to_go_stop_the_install(self):
        real = er.EldenRingModDataChecker._directory_at_path

        def lost(tree, path):
            return None if path == "DLLs" else real(tree, path)

        with mock.patch.object(er.EldenRingModDataChecker, "_directory_at_path", staticmethod(lost)):
            with self.assertRaisesRegex(RuntimeError, "Could not preserve"):
                self.standard(["natives/Mod/x.dll", "natives/Mod/assets/a.png"])

    def test_assets_the_tree_will_not_move_stop_the_install(self):
        with self.assertRaisesRegex(RuntimeError, "Could not move assets"):
            self.standard(["natives/Mod/x.dll", "natives/Mod/assets/a.png"], refuse=["assets"])

    def test_root_loader_settings_stay(self):
        tree = self.standard(["dinput8.dll", "dinput8.ini", "mod/a.dll"])
        self.assertIn("dinput8.ini", self.paths(tree))

    def test_a_dll_with_a_data_folder_of_its_own(self):
        tree = self.standard(["Mod/FreecamMod.dll", "Mod/FreecamMod.ini"])
        self.assertIn("DLLs/Freecam/FreecamMod.ini", self.paths(tree))

    def test_a_settings_file_that_cannot_move_stops_the_install(self):
        with self.assertRaisesRegex(RuntimeError, "Could not move config.ini"):
            self.standard(["Mod/a.dll", "Mod/config.ini"], refuse=["config.ini"])

    def test_fonts_the_tree_will_not_move_stop_the_install(self):
        with self.assertRaisesRegex(RuntimeError, "fonts directory"):
            self.standard(["Mod/a.dll", "Mod/fonts/f.ttf"], refuse=["fonts"])
