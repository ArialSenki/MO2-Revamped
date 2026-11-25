"""A restore that fails halfway when the rollback fails too, each in its own
way, and the windows' small leftovers."""

from __future__ import annotations

import os
from pathlib import Path
from unittest import mock

from eldenring_mo2_tools import save_isolation

from test_cov_tools_save_restore import ACCOUNT, RestoreBackup, Tool, write

OTHER = "76561198000000002"


class RollbackGaps(RestoreBackup):
    def fail_third_replace(self):
        real = os.replace
        calls = []

        def replace(source, target):
            calls.append(target)
            if len(calls) == 3:
                raise PermissionError("locked by the game")
            return real(source, target)

        return mock.patch.object(save_isolation.os, "replace", side_effect=replace)

    def test_a_new_file_is_taken_out_again_and_a_leftover_that_stays_is_noted(self):
        # the first account has nothing to restore over; the second fails
        write(self.backup / OTHER / "ER0000.sl2", b"backup-2")
        write(self.route / OTHER / "ER0000.sl2", b"old-2")
        real = Path.unlink

        def unlink(path, missing_ok=False):
            if path.name.endswith(".restoring"):
                raise OSError("antivirus")
            return real(path, missing_ok=missing_ok)

        with self.fail_third_replace(), mock.patch.object(Path, "unlink", unlink), \
                self.assertRaises(OSError) as raised:
            self.tool._restore_backup(self.backup, self.route, self.replaced_root)
        self.assertIn("could not be put back", str(raised.exception))
        self.assertFalse((self.route / ACCOUNT / "ER0000.sl2").exists())

    def test_an_old_bak_that_cant_be_put_back_and_a_marker_that_cant_be_marked(self):
        write(self.route / ACCOUNT / "ER0000.sl2", b"old")
        write(self.route / ACCOUNT / "ER0000.sl2.bak", b"old-bak")
        real_copy = save_isolation.shutil.copy2

        def copy(source, target, *args, **kwargs):
            if Path(target).name.endswith(".bak") and "replaced" not in str(target):
                raise PermissionError("antivirus")
            return real_copy(source, target, *args, **kwargs)

        with mock.patch.object(Tool, "_remove_restore_marker", side_effect=OSError("marker in use")), \
                mock.patch.object(save_isolation.shutil, "copy2", copy), \
                mock.patch.object(Tool, "_mark_restore_rolled_back", side_effect=OSError("read-only")), \
                mock.patch.object(save_isolation, "qInfo") as info, \
                self.assertRaises(OSError):
            self.tool._restore_backup(self.backup, self.route, self.replaced_root)
        self.assertTrue(any("could not mark the restore" in call[0][0] for call in info.call_args_list))

    def test_a_marker_that_cant_be_removed_after_a_clean_rollback(self):
        write(self.route / ACCOUNT / "ER0000.sl2", b"old")
        real = Path.unlink

        def unlink(path, missing_ok=False):
            if path.suffix == ".json" and path.parent.parent == self.replaced_root:
                raise OSError("in use")
            return real(path, missing_ok=missing_ok)

        with mock.patch.object(Tool, "_remove_restore_marker", side_effect=OSError("boom")), \
                mock.patch.object(Path, "unlink", unlink), self.assertRaises(OSError):
            self.tool._restore_backup(self.backup, self.route, self.replaced_root)
        self.assertEqual((self.route / ACCOUNT / "ER0000.sl2").read_bytes(), b"old")
