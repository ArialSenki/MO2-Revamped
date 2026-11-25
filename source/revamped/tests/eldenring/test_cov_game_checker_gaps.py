"""The mod data checker's remaining branches: archives wrapped in odd ways,
legacy folders, conflicts that stop a merge, DLLs and their companions that
land in different places, and layouts kept as they came."""

from __future__ import annotations

import unittest
from unittest import mock

from basic_games.games import game_eldenring_mo2 as er

from fake_organizer import FakeOrganizer, appdata_folder
from harness import make_tree
from test_cov_game_checker import tree_paths


class Base(unittest.TestCase):
    def setUp(self):
        appdata_folder()
        self.organizer = FakeOrganizer()
        self.checker = er.EldenRingModDataChecker(self.organizer, "Elden Ring MO2 Support")
        self.checker.previewing = True

    def normalize(self, paths, **options):
        return tree_paths(self.checker.normalize_standard_layout(make_tree(list(paths)), **options))

    def preserved(self, paths):
        return tree_paths(self.checker.normalize_preserved_layout(make_tree(list(paths))))

    def check(self, paths):
        return self.checker.dataLooksValid(make_tree(list(paths)))


class Validity(Base):
    def test_wrapped_payloads_are_fixable(self):
        FIXABLE = self.checker.FIXABLE
        for paths in (["Wrap/parts/a.dcx"], ["Wrap/Inner/x.dll"], ["A/B/C/parts/a.dcx"],
                      ["Drag Files Into Here/parts/a.dcx"], ["Mod/native.dll"]):
            with self.subTest(paths=paths):
                self.assertIs(self.check(paths), FIXABLE)

    def test_nothing_known_stays_invalid(self):
        self.assertIs(self.check(["Wrap/readme.xyz"]), self.checker.INVALID)

    def test_the_wrapper_depth_limit(self):
        deep = "/".join(["w"] * 12) + "/parts/a.dcx"
        self.assertIsNot(self.check([deep]), self.checker.VALID)


class Preserved(Base):
    def test_staging_and_game_folders_are_lifted(self):
        self.assertEqual(self.preserved(["Drag Files Into Here/parts/a.dcx"]), ["parts/a.dcx"])
        self.assertEqual(self.preserved(["ELDEN RING/parts/a.dcx"]), ["parts/a.dcx"])
        self.assertEqual(self.preserved(["Game/Game/parts/a.dcx", "notes.txt"]), ["notes.txt", "parts/a.dcx"])

    def test_a_level_with_game_files_is_the_root(self):
        self.assertEqual(self.preserved(["mod.dll", "Wrap/parts/a.dcx"]), ["Wrap/parts/a.dcx", "mod.dll"])
        self.assertEqual(self.preserved(["parts/a.dcx"]), ["parts/a.dcx"])
        self.assertEqual(self.preserved(["SeamlessCoop/ersc.dll", "x/parts/a.dcx"]).count("x/parts/a.dcx"), 1)

    def test_a_wrapper_that_would_replace_a_file_is_kept(self):
        paths = ["Wrap/parts/a.dcx", "parts"]
        self.assertEqual(self.preserved(paths), ["Wrap/parts/a.dcx", "parts"])

    def test_a_wrapper_that_cant_be_merged_is_kept(self):
        with mock.patch.object(er.EldenRingModDataChecker, "_merge_package_folder", return_value=False):
            self.assertEqual(self.preserved(["Wrap/parts/a.dcx"]), ["Wrap/parts/a.dcx"])


class Standard(Base):
    def test_empty_and_conflicting_legacy_folders(self):
        self.assertEqual(self.normalize(["natives/", "parts/a.dcx"]), ["parts/a.dcx"])
        # a legacy folder whose content collides with a path that is already there
        result = self.normalize(["mod/parts/a.dcx", "parts/a.dcx"])
        self.assertIn("parts/a.dcx", result)
        result = self.normalize(["natives/parts/a.dcx", "natives/x.dll", "parts/b.dcx"])
        self.assertIn("DLLs/x.dll", result)

    def test_companions_and_conflicts_of_dlls(self):
        result = self.normalize(["A/x.dll", "B/x.dll"])
        self.assertEqual(sum(1 for p in result if p.endswith("x.dll")), 2)
        result = self.normalize(["x.dll", "sub/x.dll", "DLLs/x.dll", "other/x.dll"])
        self.assertEqual(sum(1 for p in result if p.endswith("x.dll")), 4)

    def test_sidecars_of_a_dll(self):
        result = self.normalize(["Mod/mymod.dll", "Mod/mymod_config.ini", "Mod/mymod-settings.toml",
                                 "Mod/mymod.options.ini", "Mod/mymod options.ini", "Mod/other.ini"])
        self.assertIn("DLLs/mymod.options.ini", result)
        self.assertIn("DLLs/mymod options.ini", result)

    def test_assets_beside_a_native_dll(self):
        result = self.normalize(["Mod/mymod.dll", "Mod/assets/a.png", "Mod/fonts/f.ttf", "Mod/config/c.ini"])
        self.assertTrue(any(p.startswith("DLLs/") for p in result))
        result = self.normalize(["Mod/a.dll", "Mod/b.dll", "Mod/assets/a.png"])
        self.assertTrue(any(p.endswith("a.png") for p in result))

    def test_deep_trees_stop_at_the_limit(self):
        deep = "/".join(["w"] * 12)
        self.assertTrue(self.normalize([deep + "/x.dll"]))
        self.assertTrue(self.normalize([deep + "/parts/a.dcx"]))
