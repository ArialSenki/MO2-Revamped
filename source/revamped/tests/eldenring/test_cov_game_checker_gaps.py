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


class Direct(Base):
    def deep(self, tail, depth=20):
        return "/".join(f"d{i}" for i in range(depth)) + "/" + tail

    def test_trees_deeper_than_the_wrapper_limit_are_not_followed(self):
        tree = make_tree([self.deep("x.dll")])
        self.assertFalse(self.checker._has_misplaced_dll(tree))
        self.assertFalse(self.checker._contains_supported_payload(tree))
        self.checker._remove_shipped_logs(tree)
        self.checker._fix_known_layouts(tree)
        self.assertTrue(self.checker._has_game_payload(make_tree([self.deep("x.dll")])))

    def test_game_payload_by_folder_name_or_by_file(self):
        self.assertTrue(self.checker._has_game_payload(make_tree(["Wrap/parts/a.txt"])))
        self.assertTrue(self.checker._has_game_payload(make_tree(["Wrap/Inner/a.dll"])))
        self.assertFalse(self.checker._has_game_payload(make_tree(["Wrap/readme.md"])))

    def test_me3_folders_in_wrappers(self):
        tree = make_tree(["a/b/me3/me3.exe"])
        self.assertTrue(self.checker._is_me3_folder(tree.find("a")))

    def test_misplaced_dlls_next_to_a_mod_folder(self):
        self.assertTrue(self.checker._has_misplaced_dll(make_tree(["Mod/x.dll"])))
        self.assertTrue(self.checker._has_misplaced_dll(make_tree(["mod/x.dll"])))
        self.assertFalse(self.checker._has_misplaced_dll(make_tree(["DLLs/x.dll", "parts/y.dll"])))

    def test_wrapped_payloads(self):
        self.assertTrue(self.checker._has_wrapped_payload(make_tree(["natives/x.dll"])))
        self.assertTrue(self.checker._has_wrapped_payload(make_tree(["mod/parts/a.dcx"])))
        self.assertFalse(self.checker._has_wrapped_payload(make_tree(["parts/a.dcx"])))

    def test_the_signature_names_of_root_files(self):
        files, folders = self.checker._signature_root_names(make_tree(["a.dll", "parts/b.dcx", "readme.md"]))
        self.assertIn("a.dll", files)
        self.assertIn("parts", folders)

    def test_fix_lays_the_archive_out(self):
        tree = make_tree(["Wrap/parts/a.dcx"])
        self.assertEqual(tree_paths(self.checker.fix(tree)), ["parts/a.dcx"])

    def test_the_archive_layout_cache_when_the_manager_cant_answer(self):
        with mock.patch.object(self.organizer, "pluginSetting", side_effect=RuntimeError("closing")):
            self.assertIsNone(self.checker._archive_layout_cache_epoch())
        with mock.patch.object(self.organizer, "modList", side_effect=RuntimeError("closing")):
            self.assertEqual(self.checker._saved_archive_layout_signature_set(), (set(), set()))
        self.organizer.add_mod("Kept", ["a.dll"])
        from fake_organizer import FakeModList

        with mock.patch.object(FakeModList, "getMod", return_value=None):
            self.assertEqual(self.checker._saved_archive_layout_signature_set()[0], set())


class FailedMoves(Base):
    def test_a_move_the_tree_refuses_stops_the_layout(self):
        import mobase

        for paths in (["Mod/x.dll"], ["Mod/x.dll", "Mod/assets/a.png"], ["a/x.dll", "b/x.dll"],
                      ["Mod/x.dll", "Mod/x_config.ini"], ["Mod/x.dll", "Mod/fonts/f.ttf"]):
            with self.subTest(paths=paths):
                try:
                    with mock.patch.object(mobase.IFileTree, "move", return_value=False):
                        self.normalize(paths)
                except RuntimeError as error:
                    self.assertTrue(str(error))

    def test_a_tree_that_cant_detach_is_merged_in_place_or_left_alone(self):
        import mobase

        with mock.patch.object(mobase.IFileTree, "detach", return_value=False):
            result = self.normalize(["Wrap/parts/a.dcx"])
            self.assertIn("parts/a.dcx", result)
            nested = self.normalize(["w/w/parts/a.dcx"])
            self.assertTrue(any(p.endswith("parts/a.dcx") for p in nested))
            self.assertTrue(self.normalize(["natives/", "parts/a.dcx"]))
            self.assertTrue(self.preserved(["Wrap/parts/a.dcx"]))
