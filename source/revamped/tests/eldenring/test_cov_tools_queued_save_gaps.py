"""A starting save queued for a new profile when the destination changes while
it is copied, its folder is a link, or its .bak can't be placed."""

from __future__ import annotations

import os
from pathlib import Path
from unittest import mock

from eldenring_mo2_tools import save_isolation

from test_cov_tools_save_restore import ACCOUNT, PendingModes, Tool, write


class Queued(PendingModes):
    def copy(self):
        return self.tool._copy_queued_save_to_profile(self.profile, Tool.ProfileIsolated, self.item())

    def test_a_save_that_appears_while_it_is_copied(self):
        destination = self.profile / "saves" / ACCOUNT / "ER0000.sl2"

        def appears(source, target):
            write(destination, b"start")  # the same save
            raise FileExistsError("exists")

        with mock.patch.object(save_isolation.os, "rename", appears):
            self.assertEqual(self.copy(), "identical")
        destination.write_bytes(b"another")
        destination.unlink()

        def other(source, target):
            write(destination, b"another character")
            raise FileExistsError("exists")

        with mock.patch.object(save_isolation.os, "rename", other), self.assertRaises(FileExistsError):
            self.copy()

    def test_a_destination_folder_that_is_a_link(self):
        (self.profile / "saves" / ACCOUNT).mkdir(parents=True)
        with mock.patch.object(Tool, "_is_reparse_point", staticmethod(lambda path: Path(path).name == ACCOUNT)), \
                self.assertRaises(OSError):
            self.copy()

    def test_leftovers_that_cant_be_removed_do_not_stop_the_copy(self):
        real = Path.unlink

        def unlink(path, missing_ok=False):
            if path.name.endswith(".copying"):
                raise OSError("in use")
            return real(path, missing_ok=missing_ok)

        with mock.patch.object(Path, "unlink", unlink):
            self.assertEqual(self.copy(), "copied")

    def test_the_bak_beside_an_old_one(self):
        destination = self.profile / "saves" / ACCOUNT
        write(destination / "ER0000.sl2.bak", b"an older character")
        fixed = mock.Mock()
        fixed.now.return_value.strftime.return_value = "20261125-000000"
        replaced_root = self.profile / "saves Backups" / "replaced"
        (replaced_root / "20261125-000000").mkdir(parents=True)
        with mock.patch.object(save_isolation, "datetime", fixed):
            self.assertEqual(self.copy(), "copied")
        self.assertTrue((replaced_root / "20261125-000000-2" / ACCOUNT / "ER0000.sl2.bak").is_file())
        self.assertEqual((destination / "ER0000.sl2.bak").read_bytes(), b"start-bak")

    def test_a_bak_that_cant_be_moved_aside_or_copied(self):
        destination = self.profile / "saves" / ACCOUNT
        write(destination / "ER0000.sl2.bak", b"an older character")
        with mock.patch("shutil.move", side_effect=OSError("in use")), \
                mock.patch.object(save_isolation, "qInfo") as info:
            self.assertEqual(self.copy(), "copied")
        self.assertTrue(any("its .bak was not" in call[0][0] for call in info.call_args_list))
        (destination / "ER0000.sl2.bak").unlink()
        real = save_isolation.shutil.copy2

        def copy2(source, target, *args, **kwargs):
            if str(source).endswith(".bak"):
                raise OSError("disk full")
            return real(source, target, *args, **kwargs)

        (destination / "ER0000.sl2").unlink()
        with mock.patch.object(save_isolation.shutil, "copy2", copy2), \
                mock.patch.object(save_isolation, "qInfo") as info:
            self.assertEqual(self.copy(), "copied")
        self.assertTrue(any("its .bak was not" in call[0][0] for call in info.call_args_list))

    def test_a_bak_temporary_that_cant_be_removed(self):
        real = Path.unlink

        def unlink(path, missing_ok=False):
            if path.name.endswith(".bak.copying") or ".bak." in path.name:
                raise OSError("in use")
            return real(path, missing_ok=missing_ok)

        with mock.patch.object(Path, "unlink", unlink):
            self.assertEqual(self.copy(), "copied")

    def test_paths_that_cant_be_resolved(self):
        with mock.patch.object(Path, "resolve", side_effect=OSError("dead link")):
            self.assertTrue(Tool._normalized_path(self.profile))
