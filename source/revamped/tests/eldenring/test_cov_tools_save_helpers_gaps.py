"""The save tool's helpers when MO2 or the disk can't answer: the stored
mode, named save profiles, the mod list and the save formats."""

from __future__ import annotations

import uuid
from pathlib import Path
from unittest import mock

from eldenring_mo2_tools import save_isolation

from fake_organizer import FakeModList
from test_cov_tools_save_restore import ACCOUNT, PendingModes, Tool, write


class Gaps(PendingModes):
    def test_the_mode_when_the_profile_cant_say_whether_it_has_local_saves(self):
        profile = mock.Mock()
        profile.absolutePath.return_value = str(self.profile)
        profile.localSavesEnabled.side_effect = AttributeError("none")
        self.assertEqual(Tool._read_mode(profile), Tool.ProfileIsolated)
        with mock.patch.object(self.organizer, "profile", side_effect=RuntimeError("closing")):
            self.assertEqual(self.tool._effective_mode_directory(self.profile), Tool.ProfileIsolated)

    def test_named_profiles_in_a_folder_that_cant_be_listed(self):
        root = self.profile / "save_profiles"
        root.mkdir()
        real = Path.iterdir

        def iterdir(path):
            if path.name == "save_profiles":
                raise OSError("denied")
            return real(path)

        with mock.patch.object(Path, "iterdir", iterdir):
            self.assertEqual(Tool._read_named_save_profiles(self.profile, Tool.ProfileIsolated), [])

    def test_a_profile_folder_that_is_a_link_or_an_id_that_is_taken(self):
        with mock.patch.object(Tool, "_is_reparse_point", staticmethod(lambda path: Path(path).name == "save_profiles")), \
                self.assertRaises(OSError):
            self.tool._create_named_save_profile(self.profile, Tool.ProfileIsolated, "Run")
        fixed = "ab" * 16
        write(self.profile / "save_profiles" / f"{fixed}.json", b"{}")
        with mock.patch.object(save_isolation.uuid, "uuid4", return_value=uuid.UUID(fixed)), \
                self.assertRaises(FileExistsError):
            self.tool._create_named_save_profile(self.profile, Tool.ProfileIsolated, "Run")

    def test_a_starting_save_in_a_folder_that_is_a_link(self):
        with mock.patch.object(Tool, "_is_reparse_point",
                               staticmethod(lambda path: Path(path).name == ACCOUNT)), \
                self.assertRaises(OSError):
            self.tool._create_named_save_profile(self.profile, Tool.ProfileIsolated, "Run",
                                                 self.source, self.source_root)
        self.assertEqual([p for p in (self.profile / "save_profiles").glob(".*")], [])

    def test_a_mod_list_that_cant_answer(self):
        with mock.patch.object(self.organizer, "modList", side_effect=RuntimeError("closing")):
            self.assertEqual(self.tool._active_mod_folders(), [])
            self.assertEqual(self.tool._seamless_mod(), "")

    def test_save_formats_with_a_mod_folder_that_cant_be_listed(self):
        root = self.organizer.add_mod("Alt", ["x.txt"])
        real = Path.iterdir

        def iterdir(path):
            if path == root:
                raise OSError("denied")
            return real(path)

        with mock.patch.object(Path, "iterdir", iterdir):
            self.assertTrue(self.tool._detect_save_formats())

    def test_the_time_of_a_save_that_cant_be_looked_at(self):
        route = self.profile / "saves"
        write(route / "ER0000.sl2", b"x")
        with mock.patch.object(Path, "is_file", side_effect=OSError("denied")):
            self.assertIsNone(Tool._route_save_time(route, "sl2"))
