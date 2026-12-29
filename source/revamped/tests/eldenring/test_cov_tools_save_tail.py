"""The save tool's last branches: export folders that share a name, the list of
saves of other routes, restore markers that cannot be read, and the failures
of the one-save transfer (names taken, files that cannot be moved back)."""

from __future__ import annotations

import shutil
import tempfile
from datetime import datetime
from pathlib import Path
from unittest import mock

from PyQt6.QtWidgets import QAbstractButton, QComboBox, QDialog, QListWidget, QWidget

from eldenring_mo2_tools import save_isolation

import test_cov_tools_save_windows as windows
from test_cov_tools_save_routes import ACCOUNT, ToolCase, write

Tool = save_isolation.EldenRingMo2SaveIsolation


class Export(windows.WindowCase):
    def test_routes_of_one_label_get_folders_of_their_own(self):
        first = write(Path(tempfile.mkdtemp(prefix="er-a-")) / ACCOUNT / "ER0000.sl2", b"a")
        second = write(Path(tempfile.mkdtemp(prefix="er-b-")) / ACCOUNT / "ER0000.sl2", b"b")
        relative = f"{ACCOUNT}/ER0000.sl2"
        sources = [("Same label — " + relative, first, relative), ("Same label — " + relative, second, relative)]
        export = Path(tempfile.mkdtemp(prefix="er-export-"))
        self.QFileDialog.getExistingDirectory.return_value = str(export)
        with mock.patch.object(Tool, "_create_instance_save_sources", return_value=sources):
            self.tool._export_all_saves(None)
        folders = sorted(p.parent.parent.name for p in export.rglob("ER0000.sl2"))
        self.assertEqual(folders, ["Same label", "Same label (2)"])


class SaveSources(ToolCase):
    def test_a_long_instance_name_is_shortened(self):
        real = save_isolation._tr
        long_name = "A very long name for the current MO2 instance"

        def translate(text):
            return long_name if text == "Current MO2 instance" else real(text)

        write(self.profile / "saves" / ACCOUNT / "ER0000.sl2")
        with mock.patch.object(save_isolation, "_tr", translate):
            labels = [label for label, _path, _relative in self.tool._create_instance_save_sources()]
        self.assertTrue(any("A very long name for…)" in label for label in labels), labels)

    def test_a_profiles_folder_that_cannot_be_listed(self):
        write(self.profile / "saves" / ACCOUNT / "ER0000.sl2")
        real = Path.iterdir

        def iterdir(path):
            if path == self.profile.parent:
                raise OSError("denied")
            return real(path)

        with mock.patch.object(Path, "iterdir", iterdir):
            labels = [label for label, _path, _relative in self.tool._create_instance_save_sources()]
        self.assertFalse(any("standard saves" in label for label in labels))

    def test_files_outside_their_route_and_repeated_files(self):
        inside = write(self.steam / ACCOUNT / "ER0000.sl2")
        outside = write(Path(tempfile.mkdtemp(prefix="er-out-")) / "ER0000.sl2")

        def listed(root, _suffixes, _any_extension):
            return [outside, inside, inside] if root == self.steam else []

        with mock.patch.object(Tool, "_list_transferable_saves", staticmethod(listed)):
            sources = self.tool._create_instance_save_sources()
        self.assertEqual([path for _label, path, _relative in sources], [inside])


class Controls(ToolCase):
    def test_nothing_to_sync_without_the_card_or_its_boxes(self):
        dialog = QDialog()
        self.addCleanup(dialog.deleteLater)
        self.tool._sync_create_instance_game_save_profile_controls(dialog)
        card = QWidget(dialog)
        card.setObjectName(self.tool.CreateInstanceCardName)
        self.tool._sync_create_instance_game_save_profile_controls(dialog)


class Offer(ToolCase):
    def setUp(self):
        super().setUp()
        self.route = self.profile / "saves"
        self.replaced_root = self.profile / "saves Backups" / "replaced"
        write(self.route / ACCOUNT / "ER0000.sl2", b"old")
        temporary = write(self.route / ACCOUNT / ".ER0000.sl2.restoring", b"new")
        replaced = self.replaced_root / "20261101-120000"
        write(replaced / ACCOUNT / "ER0000.sl2", b"old")
        self.marker = self.tool._write_restore_marker(
            replaced, self.route, [(temporary, self.route / ACCOUNT / "ER0000.sl2")], []
        )
        self.opened = []
        services = mock.patch.object(save_isolation, "QDesktopServices")
        services.start().openUrl.side_effect = self.opened.append
        self.addCleanup(services.stop)

    def test_a_marker_that_is_no_record(self):
        self.marker.write_text("[1, 2]", encoding="utf-8")
        self.tool._offer_to_finish_restores(None, [(self.route, self.replaced_root)])
        self.assertTrue(self.marker.exists())

    def test_a_rolled_back_marker_that_cannot_be_retired(self):
        self.tool._mark_restore_rolled_back(self.marker)
        self.answers = [True]
        with mock.patch.object(Tool, "_retire_rolled_back_marker", side_effect=OSError("locked")):
            self.tool._offer_to_finish_restores(None, [(self.route, self.replaced_root)])
        self.assertEqual(len(self.opened), 1)
        self.assertTrue(self.marker.exists())


class Restore(windows.WindowCase):
    def test_the_backup_asked_for_is_the_one_selected(self):
        route = self.profile / "saves"
        for stamp in ("20261101-120000", "20261101-130000"):
            write(self.profile / "saves Backups" / "auto" / stamp / ACCOUNT / "ER0000.sl2", stamp.encode())
        wanted = self.profile / "saves Backups" / "auto" / "20261101-120000"
        seen = []

        def step(dialog):
            backups = dialog.findChild(QListWidget, "saveRestoreBackupList")
            seen.append(backups.currentItem().toolTip())
            windows.button(dialog, "Close").click()

        self.run_steps(step)
        self.tool._display_restore_dialog(self.profile, None, route, wanted)
        self.assertEqual(seen, [str(wanted)])


class Transfer(windows.WindowCase):
    def setUp(self):
        super().setUp()
        self.steam_save = write(self.steam / ACCOUNT / "ER0000.sl2", b"steam")
        self.route = Tool._profile_route_id(self.profile)

    def window(self, step, source=None, destination=None, answers=(True,)):
        self.answers = list(answers)

        def run(dialog):
            windows.choose(dialog.findChild(QComboBox, "saveTransferSourceRoute"), source or Tool.GlobalShared)
            windows.choose(dialog.findChild(QComboBox, "saveTransferDestinationRoute"), destination or self.route)
            dialog.findChild(QListWidget, "saveTransferList").setCurrentRow(0)
            step(dialog)

        self.run_steps(run)
        self.tool._display_transfer_dialog(self.profile, self.profile.name, None)
        self.assert_steps_done()

    @staticmethod
    def copy_button(dialog):
        return dialog.findChild(QAbstractButton, "saveTransferCopyButton")

    def test_nothing_selected_copies_nothing(self):
        def step(dialog):
            dialog.findChild(QListWidget, "saveTransferList").setCurrentRow(-1)
            self.copy_button(dialog).clicked.emit(False)

        self.window(step)
        self.assertEqual(self.notices, [])
        self.assertFalse((self.profile / "saves" / ACCOUNT / "ER0000.sl2").exists())

    def test_routes_that_cannot_be_resolved_are_compared_by_path(self):
        def step(dialog):
            saves = dialog.findChild(QListWidget, "saveTransferList")
            with mock.patch.object(Path, "resolve", side_effect=OSError("denied")):
                windows.choose(dialog.findChild(QComboBox, "saveTransferDestinationRoute"), Tool.GlobalShared)
                windows.choose(dialog.findChild(QComboBox, "saveTransferDestinationRoute"), self.route)
                saves.setCurrentRow(0)
            assert self.copy_button(dialog).isEnabled()

        self.window(step)

    def test_a_save_outside_its_route_is_listed_by_name(self):
        outside = write(Path(tempfile.mkdtemp(prefix="er-out-")) / "ER0000.sl2")

        def step(dialog):
            with mock.patch.object(Tool, "_list_transferable_saves", return_value=[outside]):
                windows.choose(dialog.findChild(QComboBox, "saveTransferSourceRoute"), self.route)
                windows.choose(dialog.findChild(QComboBox, "saveTransferSourceRoute"), Tool.GlobalShared)
            assert dialog.findChild(QListWidget, "saveTransferList").item(0).text() == "ER0000.sl2"

        self.window(step)

    def test_two_routes_that_are_one_folder(self):
        real = Path.resolve
        steam_folder = real(self.steam)
        profile_saves = real(self.profile / "saves")

        def resolve(path, *args, **kwargs):
            result = real(path, *args, **kwargs)
            try:
                relative = result.relative_to(profile_saves)
            except ValueError:
                return result
            return steam_folder / relative

        def step(dialog):
            with mock.patch.object(Path, "resolve", resolve):
                self.copy_button(dialog).click()

        self.window(step)
        self.assertEqual(self.notices[-1][0], "Same save file")

    def test_names_taken_in_the_backups(self):
        destination = write(self.profile / "saves" / ACCOUNT / "ER0000.sl2", b"profile")
        write(self.profile / "saves" / ACCOUNT / "ER0000.sl2.bak", b"profile-bak")
        write(self.steam / ACCOUNT / "ER0000.sl2.bak", b"steam-bak")
        fixed = datetime(2026, 11, 25, 12, 0, 0)
        clock = mock.Mock(wraps=datetime)
        clock.now.return_value = fixed
        with mock.patch.object(save_isolation, "datetime", clock):
            self.window(lambda dialog: self.copy_button(dialog).click())
            # the same moment again: the backup names are taken
            destination.write_bytes(b"profile again")
            self.window(lambda dialog: self.copy_button(dialog).click())
        kept = sorted(p.name for p in (self.profile / "saves Backups").rglob("*.sl2"))
        self.assertEqual(len(kept), 2)
        self.assertTrue(any("-2" in name for name in kept), kept)

    def test_a_copy_that_fails_and_cannot_put_anything_back(self):
        destination = write(self.profile / "saves" / ACCOUNT / "ER0000.sl2", b"profile")
        write(self.profile / "saves" / ACCOUNT / "ER0000.sl2.bak", b"profile-bak")
        real_move = shutil.move
        moves = []

        def move(source, target, *args, **kwargs):
            moves.append(source)
            if len(moves) > 2:
                raise OSError("locked")
            return real_move(source, target, *args, **kwargs)

        with mock.patch.object(save_isolation.shutil, "copy2", side_effect=OSError("disk full")), \
                mock.patch.object(save_isolation.shutil, "move", move), \
                mock.patch.object(Path, "unlink", side_effect=OSError("held")):
            self.window(lambda dialog: self.copy_button(dialog).click())
        self.assertEqual(self.notices[-1][0], "Save copy failed")
        self.assertIn("Restore error", self.notices[-1][1])
        self.assertFalse(destination.exists())
