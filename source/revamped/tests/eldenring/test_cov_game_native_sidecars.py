"""Where a native DLL's assets and fonts go when the standard layout moves the
DLL under DLLs/: beside it when the pairing is clear, left alone when it is
not, and an error (never a silent merge) when a folder is in the way."""

from __future__ import annotations

import unittest

from basic_games.games import game_eldenring_mo2 as er

from fake_organizer import FakeOrganizer, appdata_folder
from harness import make_tree
from test_cov_game_checker import tree_paths


class Sidecars(unittest.TestCase):
    def setUp(self):
        appdata_folder()
        self.checker = er.EldenRingModDataChecker(FakeOrganizer(), "Elden Ring MO2 Support")
        self.checker.previewing = True

    def normalize(self, paths):
        return tree_paths(self.checker.normalize_standard_layout(make_tree(paths)))

    def test_assets_of_a_native_follow_its_dll(self):
        cases = {
            ("natives/Mov/Mov.dll", "natives/Mov/assets/a.bin"):
                ["DLLs/Mov.dll", "DLLs/assets/a.bin"],
            # an empty assets folder already there gives way
            ("natives/Mov/Mov.dll", "natives/Mov/assets/a.bin", "DLLs/assets/"):
                ["DLLs/Mov.dll", "DLLs/assets/a.bin"],
            # two DLLs beside one assets folder: the folder goes with the pair
            ("natives/A.dll", "natives/B.dll", "natives/assets/a.bin"):
                ["DLLs/A.dll", "DLLs/B.dll", "DLLs/assets/a.bin"],
            ("natives/Mov/Mov.dll", "natives/Mov/assets/a.bin", "natives/Other/Other.dll"):
                ["DLLs/Mov.dll", "DLLs/Other.dll", "DLLs/assets/a.bin"],
        }
        for paths, expected in cases.items():
            with self.subTest(paths=paths):
                self.assertEqual(self.normalize(list(paths)), expected)

    def test_a_folder_in_the_way_is_an_error_not_a_merge(self):
        paths = ["natives/Mov/Mov.dll", "natives/Mov/assets/a.bin", "DLLs/assets/b.bin"]
        with self.assertRaises(RuntimeError) as caught:
            self.normalize(paths)
        self.assertIn("conflicting assets directory", str(caught.exception))

    def test_fonts_follow_a_single_clear_dll(self):
        cases = {
            ("Mod/Mod.dll", "Mod/fonts/f.ttf"): ["DLLs/Mod.dll", "DLLs/fonts/f.ttf"],
            ("Mod.dll", "fonts/f.ttf"): ["DLLs/Mod.dll", "DLLs/fonts/f.ttf"],
            ("DLLs/Mod.dll", "fonts/f.ttf"): ["DLLs/Mod.dll", "DLLs/fonts/f.ttf"],
            # beside the DLL of its folder when there are two
            ("A/A.dll", "B/B.dll", "A/fonts/f.ttf"):
                ["DLLs/A.dll", "DLLs/B.dll", "DLLs/fonts/f.ttf"],
            # fonts of a folder with no DLL stay where they are
            ("Mod/Mod.dll", "Other/fonts/f.ttf"): ["DLLs/Mod.dll", "Other/fonts/f.ttf"],
            # a fonts folder already beside the DLL is not merged with another
            ("DLLs/Mod.dll", "fonts/f.ttf", "DLLs/fonts/g.ttf"):
                ["DLLs/Mod.dll", "DLLs/fonts/g.ttf", "fonts/f.ttf"],
        }
        for paths, expected in cases.items():
            with self.subTest(paths=paths):
                self.assertEqual(self.normalize(list(paths)), expected)

    def test_same_named_ini_files_keep_their_folders(self):
        cases = {
            ("A/A.dll", "B/B.dll", "A/cfg.ini", "B/cfg.ini"):
                ["DLLs/A/A.dll", "DLLs/A/cfg.ini", "DLLs/B/B.dll", "DLLs/B/cfg.ini"],
            ("Mod/Mod.dll", "Mod/Mod.ini", "Mod/sub/Mod.ini"):
                ["DLLs/Mod.dll", "DLLs/Mod.ini", "DLLs/sub/Mod.ini"],
            ("Mod/Mod.dll", "Mod/Mod.ini", "x/Mod.ini", "y/Mod.ini"):
                ["DLLs/Mod.dll", "DLLs/Mod.ini", "DLLs/x/Mod.ini", "DLLs/y/Mod.ini"],
        }
        for paths, expected in cases.items():
            with self.subTest(paths=paths):
                self.assertEqual(self.normalize(list(paths)), expected)

    def test_an_ini_whose_name_is_taken_by_another_keeps_its_folder(self):
        # the DLL's own Mod.ini and an unrelated folder's Mod.ini: the install
        # used to stop with "Could not move Mod.ini into Game/DLLs"
        result = self.normalize(["Mod/Mod.dll", "Mod/Mod.ini", "x/Mod.ini"])
        self.assertEqual(result.count("DLLs/Mod.ini"), 1)
        self.assertEqual(len([p for p in result if p.endswith("Mod.ini")]), 2)
        self.assertIn("DLLs/Mod.dll", result)

    def test_sidecar_destination_without_a_parent_or_inside_dlls(self):
        records = [(make_tree(["a.ini", "b/a.ini", "c/a.ini"]).find(name), "") for name in ("a.ini",)]
        entry = records[0][0]
        two = [(entry, ""), (entry, "b")]
        check = self.checker._sidecar_destination
        self.assertEqual(check(entry, "", two), "DLLs/_archive_conflicts/root")
        self.assertEqual(check(entry, "DLLs", two), "DLLs")
        self.assertEqual(check(entry, "DLLs/sub", two), "DLLs/sub")
        self.assertEqual(check(entry, "b", two), "DLLs/b")
        self.assertEqual(check(entry, "b", [(entry, "b")]), "DLLs")


if __name__ == "__main__":
    unittest.main()
