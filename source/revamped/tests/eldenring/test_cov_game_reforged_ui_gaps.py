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


class Permissions(UiCase):
    """The yes to run Gideon, when the file or MO2's stored values fail."""

    def setUp(self):
        super().setUp()
        self.tool = reforged_ui.find_gideon(reforged_mod(self.organizer))
        (self.tool / "Gideon.exe").write_bytes(b"MZ gideon")

    def ask(self, answer=0):
        warning = mock.patch.object(reforged_ui, "qWarning")
        with quiet_ui(reforged_ui, answer=answer) as box, warning as warn:
            result = reforged_ui.allowed_to_run(None, self.tool, self.organizer, "Installer")
        return result, box.shown, [call[0][0] for call in warn.call_args_list]

    def test_a_gideon_that_cant_be_read_is_not_asked_about(self):
        (self.tool / "Gideon.exe").unlink()
        self.assertIsNone(reforged_ui.gideon_hash(self.tool))
        result, shown, warnings = self.ask()
        self.assertFalse(result)
        self.assertEqual(shown, [])
        self.assertIn("could not read", warnings[0])

    def test_stored_permissions_that_cant_be_read_ask_again(self):
        self.assertTrue(self.ask()[0])
        with mock.patch.object(self.organizer, "persistent", side_effect=RuntimeError("closing")):
            result, shown, _warnings = self.ask(answer=1)
        self.assertFalse(result)
        self.assertTrue(any("Allow it?" in entry[2] for entry in shown))

    def test_a_yes_that_cant_be_saved_still_runs_this_time(self):
        with mock.patch.object(self.organizer, "setPersistent", side_effect=RuntimeError("read only")):
            result, _shown, warnings = self.ask()
        self.assertTrue(result)
        self.assertIn("could not save the permission for Gideon: read only", warnings[0])
        # nothing was remembered: the next install asks again
        self.assertTrue(any("Allow it?" in entry[2] for entry in self.ask(answer=1)[1]))


class KeptImages(UiCase):
    """A release kept as it came: Gideon writes where the mod's own images are,
    which are set aside until the new ones are there."""

    def setUp(self):
        super().setUp()
        deploy = "mod/menu/deploy"
        self.root = self.organizer.add_mod("Kept", [
            "mod/menu/hi/01_common.tpf.dcx", f"{deploy}/Gideon.exe",
            f"{deploy}/projects/ELDENRINGReforged/project.ini",
        ])
        (self.root / deploy / "projects/ELDENRINGReforged/last-update.txt").write_text("1", encoding="utf-8")
        self.images = self.root / "mod" / "menu" / "hi"
        write_images(self.images, reforged_ui._MinimumArchive + 7)

    def test_a_previous_archive_that_cant_be_deleted_stays_after_a_good_run(self):
        real = Path.unlink

        def unlink(path, *args, **kwargs):
            if path.name.endswith(reforged_ui.PreviousSuffix):
                raise PermissionError("in use")
            return real(path, *args, **kwargs)

        with mock.patch.object(Path, "unlink", unlink), mock.patch.object(reforged_ui, "qInfo") as info:
            result, _shown = self.create(self.root)
        self.assertTrue(result)
        for name in reforged_ui.SoloFiles:
            self.assertTrue((self.images / name).is_file())
            self.assertTrue((self.images / (name + reforged_ui.PreviousSuffix)).is_file())
        self.assertEqual((self.images / "00_Solo.tpfbdt").stat().st_size, reforged_ui._MinimumArchive)
        logged = [call[0][0] for call in info.call_args_list]
        self.assertEqual(sum("stays: in use" in line for line in logged), len(reforged_ui.SoloFiles))

    def test_a_run_that_did_not_end_never_costs_the_images_set_aside(self):
        # MO2 died mid-run: the good images are the .mo2-previous, beside half-written ones
        # (or none yet, for the header); the next run keeps them and gives them back on failure
        for name in reforged_ui.SoloFiles:
            os.replace(self.images / name, self.images / (name + reforged_ui.PreviousSuffix))
        with open(self.images / "00_Solo.tpfbdt", "wb") as file:
            file.truncate(3)
        FakeRun.outcome = "fail"
        result, _shown = self.create(self.root)
        self.assertFalse(result)
        self.assertEqual((self.images / "00_Solo.tpfbdt").stat().st_size, reforged_ui._MinimumArchive + 7)
        self.assertEqual((self.images / "00_Solo.tpfbhd").read_bytes(), b"BHF4")
        self.assertFalse(any(p.name.endswith(reforged_ui.PreviousSuffix) for p in self.images.iterdir()))

    def test_images_that_cant_be_put_back_are_named_with_their_backup(self):
        FakeRun.outcome = "fail"
        real = os.replace

        def replace(source, target):
            if str(source).endswith(reforged_ui.PreviousSuffix):
                raise PermissionError("in use")
            return real(source, target)

        with mock.patch("os.replace", replace), mock.patch.object(reforged_ui, "qWarning") as warn:
            result, _shown = self.create(self.root)
        self.assertFalse(result)
        warnings = [call[0][0] for call in warn.call_args_list]
        for name in reforged_ui.SoloFiles:
            backup = self.images / (name + reforged_ui.PreviousSuffix)
            # the user's images survive under the name the log gives
            self.assertTrue(backup.is_file())
            self.assertFalse((self.images / name).exists())
            self.assertTrue(any(str(backup) in line and "could not put back" in line for line in warnings))
        self.assertEqual(
            (self.images / ("00_Solo.tpfbdt" + reforged_ui.PreviousSuffix)).stat().st_size,
            reforged_ui._MinimumArchive + 7,
        )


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
