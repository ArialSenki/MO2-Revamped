"""Native DLL consent for Elden Ring and Nightreign.

The files contain plain text. Tests inspect MO2's planned loads and launch
callbacks with stand-in dialogs, without starting a process or loading a mod.
"""

from __future__ import annotations

import hashlib
import os
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from PyQt6.QtCore import Qt
from PyQt6.QtWidgets import QMessageBox

from basic_games.games.eldenring import checks, interface, launch, native_consent, programs, recovery

from fake_organizer import FakeOrganizer, game_for
from test_cov_game_fakes import no_game_running, quiet_ui


class NativeConsent(unittest.TestCase):
    def setUp(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory(prefix="er-consent-")))
        self.enterContext(mock.patch.dict(os.environ, APPDATA=str(root)))
        self.enterContext(mock.patch.object(tempfile, "tempdir", str(root)))
        self.box = self.enterContext(quiet_ui(native_consent, launch, recovery, checks, interface, programs))
        self.organizer = FakeOrganizer(base=root)
        self.game = game_for(self.organizer)
        self.confirm = self.enterContext(mock.patch.object(self.game, "_confirm_native_dll", return_value=True))

    def sample(self, name="Example", relative="DLLs/example.dll", *, active=True):
        path = self.organizer.add_mod(name, [], active=active) / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"sample one")
        return path

    def enable(self, enabled=True):
        self.organizer.setPluginSetting(self.game.name(), self.game.NativeDllSetting, enabled)

    def planned(self, game=None):
        return [
            Path(load.library())
            for load in (game or self.game).executableForcedLoads()
            if Path(load.library()).name not in ("eldenring_mo2_bridge.dll", self.game.Me3Compat)
        ]

    def approve(self, path, mod="Example"):
        self.confirm.reset_mock()
        # MO2 has already collected its loads. New approvals apply next run.
        self.assertFalse(self.game._review_native_dlls())
        self.confirm.assert_called_once_with(mod, path, hashlib.sha256(path.read_bytes()).hexdigest())
        self.assertEqual(self.planned(), [path])

    def test_native_loading_is_opt_in_for_both_games(self):
        self.sample()
        for nightreign in (False, True):
            game = game_for(self.organizer, nightreign=True) if nightreign else self.game
            with self.subTest(game=game.name()):
                defaults = {setting.key: setting.default_value for setting in game.settings()}
                self.assertIs(defaults[game.NativeDllSetting], False)
                self.assertEqual(self.planned(game), [])
                self.assertTrue(game._review_native_dlls())
        self.confirm.assert_not_called()
        self.assertEqual(self.box.shown, [])

    def test_confirmation_displays_the_exact_file_and_defaults_to_cancel(self):
        path = self.sample()
        digest = hashlib.sha256(path.read_bytes()).hexdigest()
        with mock.patch.object(native_consent, "QMessageBox") as dialog:
            dialog.StandardButton = QMessageBox.StandardButton
            box = dialog.return_value
            box.exec.return_value = QMessageBox.StandardButton.Cancel
            confirm = type(self.game)._confirm_native_dll
            self.assertFalse(confirm(self.game, "Example", path, digest))
            box.setTextFormat.assert_called_once_with(Qt.TextFormat.PlainText)
            for value in ("Example", str(path), digest):
                self.assertIn(value, box.setText.call_args.args[0])
            box.setDefaultButton.assert_called_once_with(QMessageBox.StandardButton.Cancel)
            box.setEscapeButton.assert_called_once_with(QMessageBox.StandardButton.Cancel)
            box.deleteLater.assert_called_once()
            box.exec.return_value = QMessageBox.StandardButton.Yes
            self.assertTrue(confirm(self.game, "Example", path, digest))

    def test_switch_and_refresh_alone_do_not_grant_consent(self):
        path = self.sample()
        self.enable()
        self.assertEqual(self.planned(), [])
        self.assertEqual(self.planned(), [])
        self.confirm.assert_not_called()
        self.assertEqual(self.box.shown, [])
        self.approve(path)
        self.assertIn("information", [kind for kind, *_ in self.box.shown])
        # The next plugin instance reads the decision from the organizer.
        reopened = game_for(self.organizer)
        with mock.patch.object(reopened, "_confirm_native_dll") as confirm:
            self.assertTrue(reopened._review_native_dlls())
            self.assertEqual(self.planned(reopened), [path])
            confirm.assert_not_called()

    def test_approval_is_specific_to_the_winning_mod(self):
        first = self.sample()
        self.enable()
        self.approve(first)
        other = self.sample("Other")
        self.assertEqual(self.planned(), [])
        self.approve(other, "Other")

    def test_approval_for_elden_ring_is_not_a_nightreign_approval(self):
        path = self.sample()
        self.enable()
        self.approve(path)
        night = game_for(self.organizer, nightreign=True)
        self.assertEqual(self.planned(night), [])
        with mock.patch.object(night, "_confirm_native_dll", return_value=True) as confirm:
            self.assertFalse(night._review_native_dlls())
            confirm.assert_called_once()
        self.assertEqual(self.planned(night), [path])

    def test_same_mod_and_name_in_a_different_folder_need_new_consent(self):
        path = self.sample()
        self.enable()
        self.approve(path)
        moved = path.parent / "New folder" / path.name
        moved.parent.mkdir()
        path.rename(moved)
        self.assertEqual(self.planned(), [])
        self.approve(moved)

    def test_replacing_the_bytes_requires_new_consent(self):
        path = self.sample()
        self.enable()
        self.approve(path)
        path.write_bytes(b"sample two")
        self.assertEqual(self.planned(), [])
        self.approve(path)

    def test_replacing_the_file_while_the_dialog_is_open_cancels_the_batch(self):
        path = self.sample()
        self.enable()

        def update_during_review(mod, library, digest):
            path.write_bytes(b"sample two")
            return True

        self.confirm.side_effect = update_during_review
        self.assertFalse(self.game._review_native_dlls())
        self.assertEqual(self.planned(), [])
        self.assertEqual([kind for kind, *_ in self.box.shown], ["warning"])
        self.confirm.side_effect = None
        self.approve(path)

    def test_declining_one_of_two_files_keeps_neither_approval(self):
        root = self.sample(relative="example.dll")
        nested = self.sample("Other")
        self.enable()
        self.confirm.side_effect = [True, False]
        self.assertFalse(self.game._review_native_dlls())
        self.assertEqual(self.confirm.call_count, 2)
        self.assertEqual(self.planned(), [])
        self.confirm.side_effect = None
        self.confirm.reset_mock()
        self.assertFalse(self.game._review_native_dlls())
        self.assertEqual(self.confirm.call_count, 2)
        self.assertCountEqual(self.planned(), [root, nested])

    def test_inactive_and_profile_disabled_files_need_no_prompt(self):
        self.sample("Inactive", active=False)
        path = self.sample()
        self.organizer.write_profile_ini(
            "[RevampedNativeProfile]\nversion = 2\n"
            "native_1 = DLLs/example.dll\nmod_1 = Example\nenabled_1 = false\n"
        )
        self.enable()
        self.assertTrue(self.game._review_native_dlls())
        self.confirm.assert_not_called()
        self.assertEqual(self.planned(), [])
        self.organizer.write_profile_ini("[Startup]\n")
        self.approve(path)

    def test_invalid_native_profile_does_not_fall_back_to_all_approved_files(self):
        path = self.sample()
        self.enable()
        self.approve(path)
        self.organizer.write_profile_ini("[RevampedNativeProfile]\nbogus = 1\n")
        self.assertEqual(self.planned(), [])
        self.assertEqual(self.game._native_profile_for_launch(self.organizer.profile(), False), (True, None))

    def test_switching_loading_off_revokes_existing_consent(self):
        path = self.sample()
        self.enable()
        self.approve(path)
        self.organizer.setPluginSetting(self.game.name(), self.game.SaveBackupsSetting, 3)
        self.assertEqual(self.planned(), [path])
        self.enable(False)
        self.enable()
        self.assertEqual(self.planned(), [])
        self.approve(path)

    def test_unavailable_approval_store_does_not_authorize_the_file(self):
        path = self.sample()
        self.enable()
        with mock.patch.object(self.organizer, "setPersistent", side_effect=RuntimeError("busy")):
            self.assertFalse(self.game._review_native_dlls())
        self.assertEqual(self.planned(), [])
        self.approve(path)
        with mock.patch.object(self.organizer, "persistent", side_effect=RuntimeError("busy")):
            self.assertEqual(self.planned(), [])
        self.assertEqual(self.planned(), [path])
        with mock.patch.object(self.organizer, "setPersistent", side_effect=RuntimeError("busy")):
            self.game._forget_native_dlls()
        self.assertEqual(self.planned(), [])

    def test_forgetting_approvals_also_drops_the_seamless_initializer(self):
        path = self.sample(relative="SeamlessCoop/ersc.dll")
        self.enable()
        self.assertEqual(self.game._seamless_initializer(), [])
        self.approve(path)
        self.assertEqual([entry["library"] for entry in self.game._seamless_initializer()], [path])
        self.game._forget_native_dlls()
        self.assertEqual(self.planned(), [])
        self.assertEqual(self.game._seamless_initializer(), [])

    def test_disabled_seamless_does_not_change_convergence_saves_or_ask_for_a_password(self):
        source = self.sample(relative="SeamlessCoop/ersc.dll")
        source.with_name("ersc_settings.ini").write_text("[PASSWORD]\ncooppassword =\n", encoding="utf-8")
        self.organizer.add_mod("Convergence", ["me3/convergence.me3"])
        self.assertTrue(self.game._seamless_password_ready("eldenring.exe"))
        self.assertEqual(self.box.shown, [])
        self.assertEqual(self.game._mod_save_extension()[0], self.game.ConvergenceSaveExtension)

    def test_convergence_copy_is_reviewed_again_after_same_size_update(self):
        source = self.sample(relative="SeamlessCoop/ersc.dll")
        self.organizer.add_mod("Convergence", ["me3/convergence.me3"])
        copy = self.organizer.base / self.game.ConvergenceSeamlessFolder / "SeamlessCoop" / source.name
        self.enable()
        self.approve(copy)
        stamp = source.stat()
        source.write_bytes(b"sample two")
        os.utime(source, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
        self.assertEqual(self.planned(), [])
        self.assertEqual(copy.read_bytes(), source.read_bytes())
        self.assertEqual(self.game._seamless_initializer(), [])
        self.approve(copy)

    def test_rejected_review_stops_the_launch_before_save_preparation(self):
        self.sample()
        self.enable()
        self.confirm.return_value = False
        self.game._local_savegames_feature.prepareProfile(self.organizer.profile())
        app = str(self.organizer.game_dir / "Game" / "eldenring.exe")
        with no_game_running(self.game), mock.patch.object(launch, "_running_processes", return_value=[]), \
                mock.patch.object(self.game, "_backup_route_saves") as backup, \
                mock.patch.object(self.game, "_hide_existing_global_save_directories") as hide, \
                mock.patch.object(self.game, "_activate_profile_config_environment") as activate:
            self.assertFalse(self.game._prepare_profile_launch(app, None, ""))
        self.confirm.assert_called_once()
        backup.assert_not_called()
        hide.assert_not_called()
        activate.assert_not_called()
        self.assertEqual(self.planned(), [])
