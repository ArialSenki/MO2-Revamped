"""Cyberpunk 2077's remaining branches: archives cut short, frameworks a mod
needs from odd places, installer layouts that can't be fixed, and the game
plugin's folders and files that can't be read."""

from __future__ import annotations

import json
import os
import struct
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import mobase
from PyQt6.QtCore import QDir

from basic_games.games import game_cyberpunk2077 as plugin_module
from basic_games.games.cyberpunk2077 import archives, frameworks, layout
from basic_games.games.cyberpunk2077.layout import CyberpunkModDataChecker
from harness import make_tree, tree_paths
from test_cov_check_and_game import Base


class ArchiveTest(unittest.TestCase):
    def test_index_cut_short(self):
        path = Path(tempfile.mkdtemp(prefix="cp77-gap-")) / "a.archive"
        header = archives._HEADER.pack(archives.MAGIC, 12, archives._HEADER.size, 40, 0, 0, 0)
        path.write_bytes(header)
        with self.assertRaises(archives.ArchiveError):
            archives.read_hashes(path)


class FrameworkTest(unittest.TestCase):
    def test_needs_from_odd_folders(self):
        needs = frameworks.needed_by_tree(make_tree([
            "r6/audioware/a.yml",
            "mods/Red/archives/x.xl",
        ]))
        self.assertIn("audioware", needs)
        self.assertIn("archivexl", needs)

    def test_codeware_scan_budget_and_missing_scripts(self):
        tmp = Path(tempfile.mkdtemp(prefix="cp77-gap-"))
        self.assertFalse(frameworks.imports_codeware(tmp, ["a.reds"], [0]))
        budget = [1]
        self.assertFalse(frameworks.imports_codeware(tmp, ["gone.reds", "b.reds"], budget))
        self.assertEqual(budget, [0])

    def test_modded_folder_that_cant_be_listed(self):
        game = Path(tempfile.mkdtemp(prefix="cp77-gap-"))
        (game / "r6/cache/modded").mkdir(parents=True)
        with mock.patch("os.scandir", side_effect=OSError("locked")):
            report = frameworks.analyze([], None, game)
        self.assertFalse(report.outside_redmod_deploy)


class LayoutGapsTest(unittest.TestCase):
    def test_small_helpers(self):
        self.assertEqual(layout.suffixes_in(None, (".dll",)), set())
        tree = make_tree(["a/b.txt"])
        self.assertFalse(layout._is_doc(tree[0]))

    def test_unwrap_names_and_failures(self):
        tree = make_tree(["__mo2_revamped_unwrap__", "Wrap/x.txt"])
        inner = tree.find("Wrap")
        layout.unwrap(tree, inner)
        self.assertIn("x.txt", tree_paths(tree))
        # a move that doesn't happen leaves the tree alone
        refusing = mock.MagicMock()
        refusing.exists.return_value = False
        refusing.move.return_value = False
        layout.unwrap(refusing, mock.MagicMock())
        refusing.find.assert_not_called()
        # the moved folder not found afterwards
        fake = mock.MagicMock()
        fake.exists.return_value = False
        fake.move.return_value = True
        fake.find.return_value = None
        layout.unwrap(fake, mock.MagicMock())
        fake.insert.assert_not_called()

    def test_fix_without_a_wrapper_breaks_off(self):
        tree = make_tree(["junk.xyz"])
        self.assertIs(CyberpunkModDataChecker().fix(tree), tree)
        self.assertEqual(tree_paths(tree), ["junk.xyz"])

    def test_root_builder_cet_without_mods(self):
        tree = make_tree(["bin/x64/version.dll", "bin/x64/plugins/cyber_engine_tweaks/config.json"])
        CyberpunkModDataChecker(lambda: True).fix(tree)
        self.assertTrue(any(p.startswith("root/bin/x64/plugins/cyber_engine_tweaks") for p in tree_paths(tree)))


class GameGapsTest(Base):
    def test_saves_without_their_files(self):
        folder = self.tmp / "save"
        folder.mkdir()
        save = plugin_module.CyberpunkSaveGame(folder)
        self.assertEqual(save.getCreationTime().toSecsSinceEpoch(), 0)
        with mock.patch.object(Path, "iterdir", side_effect=OSError("locked")):
            self.assertEqual(save.allFiles(), [])
        with mock.patch.object(Path, "glob", side_effect=OSError("locked")):
            self.assertEqual(self.game.listSaves(QDir(str(self.tmp))), [])

    def test_save_with_a_date(self):
        folder = self.tmp / "dated"
        folder.mkdir()
        (folder / "sav.dat").write_bytes(b"x")
        meta = {"Data": {"metadata": {"name": "N", "timestampString": "12:30:45, 3.11.2026"}}}
        (folder / "metadata.9.json").write_text(json.dumps(meta), encoding="utf-8")
        save = plugin_module.CyberpunkSaveGame(folder)
        info = plugin_module.parse_cyberpunk_save_metadata(folder, save)
        self.assertIn("Date", info)

    def test_hash_of_a_missing_file(self):
        self.assertEqual(plugin_module._file_hash(self.tmp / "gone"), "")

    def test_redmod_output_that_cant_be_removed_or_read(self):
        self.install(["tools/redmod/bin/redMod.exe"])
        deployed = self.organizer.overwrite / self.game._redmod_deploy_path / "x.bin"
        deployed.parent.mkdir(parents=True)
        deployed.write_bytes(b"x")
        with mock.patch.object(Path, "unlink", side_effect=OSError("in use")), \
                mock.patch.object(plugin_module, "log_warning") as warn:
            self.game._clean_deployed_redmod()
        self.assertIn("in use", warn.call_args[0][0])
        folder = self.tmp / "redmod"
        (folder).mkdir()
        (folder / "f.txt").write_text("x")
        real_stat = Path.stat

        def stat(path, *a, **k):
            if path.name in ("f.txt", "redMod.exe") or path.name.lower().endswith("2077.exe"):
                raise OSError("gone")
            return real_stat(path, *a, **k)

        with mock.patch.object(Path, "stat", stat):
            self.assertTrue(self.game._redmod_fingerprint(["m"], [folder]))

    def test_cache_that_cant_be_copied_is_a_warning(self):
        game_dir = self.install()
        self.set("clear_cache_after_game_update", True)
        with mock.patch.object(self.game, "_is_cache_file_updated", return_value=True), \
                mock.patch("shutil.copy2", side_effect=OSError("disk full")), \
                mock.patch.object(plugin_module, "log_warning") as warn:
            self.game._map_cache_files()
        self.assertIn("disk full", warn.call_args[0][0])


if __name__ == "__main__":
    unittest.main()
