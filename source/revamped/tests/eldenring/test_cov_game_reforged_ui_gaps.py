"""Reforged's UI images: folders and files that can't be read or written, a
tool kept as it came, Gideon that can't start or goes quiet, and the
pseudoconsole calls Windows refuses."""

from __future__ import annotations

import ctypes
import os
import shutil
from pathlib import Path
from unittest import mock

from basic_games.games.eldenring import reforged_ui

from test_reforged_ui import RealRun, FakeRun, UiCase, quiet_ui, reforged_mod, write_images


class Unreadable(UiCase):
    def deny(self, name):
        real = Path.is_file

        def is_file(path):
            if path.name == name:
                raise OSError("denied")
            return real(path)

        return mock.patch.object(Path, "is_file", is_file)

    def test_tool_search_and_mod_check_survive_a_folder_that_denies_access(self):
        root = reforged_mod(self.organizer)
        with self.deny("Gideon.exe"):
            self.assertIsNone(reforged_ui.find_gideon(root))
        with self.deny("reforged.dll"):
            self.assertFalse(reforged_ui.is_reforged_mod(root))

    def test_archive_stamp_and_providers_that_can_not_be_read(self):
        root = reforged_mod(self.organizer)
        write_images(root / "menu/hi")
        tool = reforged_ui.find_gideon(root)
        real_stat = Path.stat

        def stat(path, *args, **kwargs):
            if path.name == "00_Solo.tpfbdt":
                raise OSError("denied")
            return real_stat(path, *args, **kwargs)

        with mock.patch.object(Path, "stat", stat):
            self.assertFalse(reforged_ui._archive_ready(root / "menu/hi"))
        with mock.patch.object(Path, "read_text", side_effect=OSError("denied")):
            self.assertEqual(reforged_ui._project_version(tool), "")
        self.organizer.add_mod("Other", ["menu/hi/00_Solo.tpfbhd"])
        with self.deny("00_Solo.tpfbhd"):
            others, _winner = reforged_ui.other_providers(
                [("Other", self.organizer.mods / "Other", True)], "ELDEN RING Reforged")
        self.assertEqual(others, [])

    def test_a_release_kept_as_it_came_has_its_images_under_mod(self):
        root = self.organizer.add_mod("Kept", ["DLLs/reforged.dll", "mod/menu/deploy/Gideon.exe",
                                               "mod/menu/deploy/projects/ELDENRINGReforged/project.ini"])
        tool = reforged_ui.find_gideon(root)
        self.assertEqual(reforged_ui.images_folder(root, tool), root / "mod" / "menu" / "hi")

    def test_nothing_to_move_when_the_images_are_made_in_place(self):
        root = reforged_mod(self.organizer)
        write_images(root / "menu" / "hi")
        # a tool whose own folder is the game's: Gideon's output is already there
        reforged_ui._place(root / "menu" / "deploy", root)
        self.assertTrue((root / "menu" / "hi" / "00_Solo.tpfbhd").is_file())

    def test_online_launcher_link_that_fails_is_only_logged(self):
        root = reforged_mod(self.organizer, online=True)
        tool = reforged_ui.find_gideon(root)
        write_images(tool.parent.parent / "menu" / "hi")
        with mock.patch("os.link", side_effect=OSError("not on this drive")), \
                mock.patch.object(reforged_ui, "qInfo") as info:
            reforged_ui._place(tool, root)
        self.assertTrue(any("not linked" in call[0][0] for call in info.call_args_list))

    def test_free_space_that_cant_be_asked_is_taken_as_enough(self):
        root = reforged_mod(self.organizer)
        with mock.patch.object(shutil, "disk_usage", side_effect=OSError("denied")):
            self.assertIsNone(reforged_ui.check_before_run(root, self.game_dir))

    def test_remove_partial_ignores_a_file_in_use(self):
        folder = self.game_dir / "partial"
        write_images(folder)
        with mock.patch.object(Path, "unlink", side_effect=OSError("in use")):
            reforged_ui._remove_partial(folder)


class RunFailures(UiCase):
    def test_an_old_archive_that_cant_be_removed(self):
        root = reforged_mod(self.organizer)
        made = root / "_ReforgedTools" / "menu" / "hi"
        write_images(made)
        with mock.patch.object(Path, "unlink", side_effect=PermissionError("in use")):
            result, shown = self.create(root)
        self.assertFalse(result)
        self.assertEqual(shown[0][0], "warning")
        self.assertIn("couldn't remove", shown[0][2])

    def test_gideon_that_cant_start(self):
        root = reforged_mod(self.organizer)
        with mock.patch.object(FakeRun, "start", side_effect=OSError("blocked by antivirus")):
            result, shown = self.create(root)
        self.assertFalse(result)
        self.assertIn("blocked by antivirus", shown[0][2])

    def test_a_run_that_goes_quiet_for_fifteen_minutes_is_stopped(self):
        FakeRun.outcome = "hang"
        root = reforged_mod(self.organizer)
        with mock.patch.object(FakeRun, "poll", lambda run: ("working...\n", 1000.0)):
            result, _shown = self.create(root)
        self.assertFalse(result)
        self.assertTrue(FakeRun.instances[0].stopped)

    def test_images_that_cant_be_put_in_the_mod(self):
        root = reforged_mod(self.organizer)
        with mock.patch.object(reforged_ui, "_place", side_effect=OSError("disk full")):
            result, shown = self.create(root)
        self.assertFalse(result)
        self.assertIn("disk full", shown[-1][2])


class PseudoConsole(UiCase):
    """Windows refusing each step of the console Gideon runs in."""

    def start_with(self, **answers):
        api = mock.MagicMock()
        defaults = {"CreatePipe": 1, "CreatePseudoConsole": 0,
                    "InitializeProcThreadAttributeList": 1, "UpdateProcThreadAttribute": 1,
                    "CreateProcessW": 1}
        defaults.update(answers)
        for name, value in defaults.items():
            getattr(api, name).return_value = value
        api.CreatePipe.side_effect = answers.get("pipes")
        run = RealRun(self.game_dir)
        with mock.patch.object(reforged_ui, "_k32", api), mock.patch("ctypes.get_last_error", return_value=5), \
                mock.patch("ctypes.WinError", lambda code: OSError(f"error {code}")):
            with self.assertRaises(OSError):
                run._start_pseudoconsole()
        return api

    def test_first_pipe_refused(self):
        self.start_with(pipes=[0])

    def test_second_pipe_refused_closes_the_first(self):
        api = self.start_with(pipes=[1, 0])
        self.assertGreaterEqual(api.CloseHandle.call_count, 2)

    def test_attribute_list_and_pseudoconsole_attribute_refused(self):
        self.start_with(InitializeProcThreadAttributeList=0)
        self.start_with(UpdateProcThreadAttribute=0)
