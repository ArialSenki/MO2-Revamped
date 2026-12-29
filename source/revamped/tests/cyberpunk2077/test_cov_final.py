"""Cyberpunk 2077's deployment helpers when the file system or Wine says no:
the game's settings that can't be taken back, copies that can't be cleaned up,
old caches that can't be removed."""

from __future__ import annotations

import os
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from basic_games.games.cyberpunk2077 import deploy


class WineTest(unittest.TestCase):
    def test_wine_is_told_by_its_own_function_in_ntdll(self):
        class Plain:
            pass

        class Wine:
            def wine_get_version(self):
                return "9.0"

        with mock.patch("ctypes.WinDLL", return_value=Wine(), create=True):
            self.assertTrue(deploy.under_wine())
        with mock.patch("ctypes.WinDLL", return_value=Plain(), create=True):
            self.assertFalse(deploy.under_wine())

    def test_a_system_that_cant_load_ntdll_isnt_wine(self):
        with mock.patch("ctypes.WinDLL", side_effect=OSError("no ntdll"), create=True):
            self.assertFalse(deploy.under_wine())
        with mock.patch("ctypes.WinDLL", side_effect=AttributeError("no WinDLL"), create=True):
            self.assertFalse(deploy.under_wine())


class FilesThatCantBeHandledTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="cp77-final-"))
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.state = self.tmp / "state"
        self.mine = self.tmp / "profile" / "UserSettings.json"
        self.mine.parent.mkdir()
        self.mine.write_text('{"mine": 1}')
        os.utime(self.mine, (1_000_000, 1_000_000))
        target = deploy.settings_target(self.mine)
        self.copy = self.state / "collected" / "20261215-020000" / target / "UserSettings.json"
        self.copy.parent.mkdir(parents=True)
        self.copy.write_text('{"game": 2}')

    def test_a_settings_file_that_cant_be_copied_stays_for_the_next_start(self):
        warned = []
        with mock.patch.object(shutil, "copy2", side_effect=PermissionError("in use")), \
                mock.patch.object(deploy, "log_warning", warned.append):
            self.assertFalse(deploy.take_back_settings(self.state, self.mine))
        self.assertEqual(self.mine.read_text(), '{"mine": 1}')
        self.assertTrue(self.copy.is_file())
        self.assertEqual(len(warned), 1)
        self.assertIn("could not take back the game's UserSettings.json", warned[0])
        self.assertIn("in use", warned[0])
        # the next start, with the file free: taken back
        self.assertTrue(deploy.take_back_settings(self.state, self.mine))
        self.assertEqual(self.mine.read_text(), '{"game": 2}')

    def test_a_copy_that_cant_be_cleaned_up_doesnt_undo_taking_it_back(self):
        with mock.patch.object(Path, "unlink", side_effect=PermissionError("in use")):
            self.assertTrue(deploy.take_back_settings(self.state, self.mine))
        self.assertEqual(self.mine.read_text(), '{"game": 2}')
        self.assertTrue(self.copy.is_file())

    def test_an_old_cache_that_cant_be_removed_is_named_and_the_rest_go(self):
        replaced = self.state / "replaced"
        for stamp in ("1", "2", "3", "4", "5"):
            (replaced / stamp).mkdir(parents=True)
        real = shutil.rmtree

        def rmtree(path, *args, **kwargs):
            if Path(path).name == "1":
                raise PermissionError("in use")
            return real(path, *args, **kwargs)

        warned = []
        with mock.patch.object(shutil, "rmtree", rmtree), mock.patch.object(deploy, "log_warning", warned.append):
            deploy.prune_replaced(self.state, kept=3)
        self.assertEqual(sorted(p.name for p in replaced.iterdir()), ["1", "3", "4", "5"])
        self.assertEqual(warned, [f"Cyberpunk 2077: could not remove {replaced / '1'}: in use"])


if __name__ == "__main__":
    unittest.main()
