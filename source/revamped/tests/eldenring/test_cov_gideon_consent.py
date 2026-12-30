"""Reforged reinstalls through the real post-install callback.

The tool and all its dependencies are plain text. UiCase replaces GideonRun,
the progress dialog, the timer and the event loop. No program is launched.
"""

from __future__ import annotations

import hashlib
import os
import stat
import tempfile
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from basic_games.games.eldenring import reforged_ui
from eldenring_mo2_archive_installer import installer
from eldenring_mo2_tools import reforged_ui_tool

from fake_organizer import game_for
from test_reforged_ui import FakeBox, FakeRun, UiCase, quiet_ui, reforged_mod


class GideonConsent(UiCase):
    def setUp(self):
        private = self.enterContext(tempfile.TemporaryDirectory(prefix="er-gideon-"))
        self.enterContext(mock.patch.object(tempfile, "tempdir", private))
        super().setUp()
        self.game = game_for(self.organizer)
        self.organizer.refresh = mock.Mock()
        self.installer = installer.EldenRingArchiveInstaller()
        self.assertTrue(self.installer.init(self.organizer))
        self.enterContext(mock.patch.object(self.installer, "_parentWidget", return_value=None))
        # The callback catches exceptions to keep the mod installed. Surface
        # unexpected exceptions even when the expected outcome is no run.
        self.errors = self.enterContext(mock.patch.object(installer, "qCritical"))
        self.enterContext(mock.patch.object(reforged_ui, "_MinimumArchive", 1))
        self.enterContext(mock.patch.object(
            reforged_ui.shutil, "disk_usage", return_value=SimpleNamespace(free=reforged_ui.NeededSpace)
        ))
        self.add_example("ELDEN RING Reforged")
        self.revision = 0
        self.starts = self.enterContext(mock.patch.object(FakeRun, "start", autospec=True, side_effect=self.finish))

    def add_example(self, name):
        self.name = name
        self.root = reforged_mod(self.organizer, name)
        self.tool = reforged_ui.find_gideon(self.root)
        self.project = self.tool / "projects" / reforged_ui.Project
        self.exe = self.tool / "Gideon.exe"
        self.dependency = self.tool / "example.dll"
        self.exe.write_text("example program one", encoding="utf-8")
        self.dependency.write_text("example library one", encoding="utf-8")
        (self.root / "DLLs/reforged.dll").write_text("example mod", encoding="utf-8")

    def finish(self, run):
        """Create tiny text placeholders for the two output archives."""
        folder = run.tool.parent.parent / "menu" / "hi"
        folder.mkdir(parents=True, exist_ok=True)
        for name in reforged_ui.SoloFiles:
            (folder / name).write_text(f"sample {self.revision}", encoding="utf-8")
        run.finished = True
        run.exit_code = 0

    def stored(self):
        return self.organizer.persistent(self.installer.name(), reforged_ui.AllowedKey, "")

    def reinstall(self, *, answer, asks, runs):
        # Reforged updated its images, so the callback must consider Gideon
        # again. A refusal must leave the previous images and mod intact.
        self.revision += 1
        (self.project / "last-update.txt").write_text(str(self.revision), encoding="utf-8")
        before = self.starts.call_count
        images = [self.root / "menu" / "hi" / name for name in reforged_ui.SoloFiles]
        previous = [path.read_bytes() if path.is_file() else None for path in images]
        with quiet_ui(reforged_ui, answer=answer) as box:
            self.installer._create_reforged_ui_images(self.name, str(self.root))
        self.errors.assert_not_called()
        prompts = [text for kind, _, text in box.shown if kind == "box" and "Allow it?" in text]
        self.assertEqual(len(prompts), int(asks), box.shown)
        self.assertEqual(self.starts.call_count - before, int(runs), box.shown)
        self.assertTrue((self.root / "DLLs/reforged.dll").is_file())
        if runs:
            self.assertTrue(reforged_ui.up_to_date(self.root))
            self.assertEqual(self.starts.call_args.args[0].tool, self.tool)
        else:
            self.assertEqual([path.read_bytes() if path.is_file() else None for path in images], previous)
        return box.shown

    def approve(self):
        self.reinstall(answer=0, asks=True, runs=True)
        self.assertIn(reforged_ui.gideon_hash(self.tool), self.stored().split(","))

    def test_texture_refresh_and_reinstall_with_unchanged_files_need_no_prompt(self):
        self.approve()
        stored = self.stored()
        textures = self.project / "solo"
        textures.mkdir()
        (textures / "example.tpf.dcx").write_text("new picture", encoding="utf-8")
        self.dependency.touch()
        self.reinstall(answer=None, asks=False, runs=True)
        self.assertEqual(self.stored(), stored)

    def test_same_tool_reinstalled_in_another_mod_folder_is_recognized(self):
        self.approve()
        self.add_example("Reforged copy")
        self.reinstall(answer=None, asks=False, runs=True)

    def test_documentation_and_log_changes_require_no_new_decision(self):
        self.approve()
        for name in ("notes.txt", "Readme.md", "events.log"):
            (self.tool / name).write_text("new notes", encoding="utf-8")
        self.reinstall(answer=None, asks=False, runs=True)

    def test_configuration_change_requires_new_approval(self):
        config = self.tool / "Gideon.runtimeconfig.json"
        config.write_text('{"sample": 1}', encoding="utf-8")
        self.approve()
        config.write_text('{"sample": 2}', encoding="utf-8")
        self.reinstall(answer=1, asks=True, runs=False)

    def test_added_dependency_requires_new_approval(self):
        self.approve()
        added = self.tool / "helpers" / "extra.DLL"
        added.parent.mkdir()
        added.write_text("new component", encoding="utf-8")
        self.reinstall(answer=1, asks=True, runs=False)
        self.approve()
        self.reinstall(answer=None, asks=False, runs=True)

    def test_removed_dependency_requires_new_approval(self):
        self.approve()
        self.dependency.unlink()
        self.reinstall(answer=None, asks=True, runs=False)
        self.approve()

    def test_dependency_moved_with_unchanged_contents_requires_new_approval(self):
        self.approve()
        self.dependency.rename(self.tool / "renamed.dll")
        self.reinstall(answer=1, asks=True, runs=False)

    def test_same_size_dependency_update_with_original_timestamp_requires_new_approval(self):
        self.approve()
        first = self.stored()
        info = self.dependency.stat()
        self.dependency.write_text("example library two", encoding="utf-8")
        os.utime(self.dependency, ns=(info.st_atime_ns, info.st_mtime_ns))
        self.reinstall(answer=1, asks=True, runs=False)
        self.assertEqual(self.stored(), first)
        self.approve()
        self.reinstall(answer=None, asks=False, runs=True)

    def test_program_change_requires_new_approval_even_with_same_dependencies(self):
        self.approve()
        self.exe.write_text("example program two", encoding="utf-8")
        self.reinstall(answer=1, asks=True, runs=False)
        self.approve()

    def test_old_executable_only_approval_requires_review(self):
        legacy = hashlib.sha256(self.exe.read_bytes()).hexdigest()
        self.organizer.setPersistent(self.installer.name(), "reforged_gideon_allowed", legacy)
        self.reinstall(answer=1, asks=True, runs=False)
        self.approve()
        self.reinstall(answer=None, asks=False, runs=True)

    def test_revocation_requires_review_even_if_nothing_changed(self):
        self.approve()
        self.organizer.setPersistent(self.installer.name(), reforged_ui.AllowedKey, "")
        self.reinstall(answer=None, asks=True, runs=False)
        self.assertFalse(self.stored())
        self.approve()

    def test_update_during_the_prompt_discards_the_decision(self):
        respond = FakeBox.exec

        def finish_update(box):
            self.dependency.write_text("updated during review", encoding="utf-8")
            return respond(box)

        with mock.patch.object(FakeBox, "exec", finish_update):
            shown = self.reinstall(answer=0, asks=True, runs=False)
        self.assertEqual(shown[-1][0], "warning")
        self.assertIn("could not verify", shown[-1][2])
        self.assertFalse(self.stored())
        self.approve()

    def test_permission_dialog_defaults_to_not_now(self):
        with mock.patch.object(FakeBox, "setDefaultButton") as default:
            shown = self.reinstall(answer=None, asks=True, runs=False)
        self.assertEqual(default.call_args.args[0].text, "Not now")
        self.assertIn("Gideon.exe", shown[0][2])
        self.assertFalse(self.stored())

    def test_update_between_approval_and_creation_cancels_the_automatic_run(self):
        self.approve()
        create = reforged_ui.create_images

        def finish_update(*args, **kwargs):
            self.dependency.write_text("updated before creation", encoding="utf-8")
            return create(*args, **kwargs)

        with mock.patch.object(reforged_ui, "create_images", side_effect=finish_update) as requested:
            shown = self.reinstall(answer=None, asks=False, runs=False)
        requested.assert_called_once()
        self.assertEqual(shown[-1][0], "warning")
        self.assertIn("could not verify", shown[-1][2])
        self.reinstall(answer=1, asks=True, runs=False)

    def test_unavailable_approval_store_never_grants_a_future_run(self):
        with mock.patch.object(self.organizer, "setPersistent", side_effect=RuntimeError("busy")):
            self.reinstall(answer=0, asks=True, runs=True)
        self.assertFalse(self.stored())
        self.approve()
        with mock.patch.object(self.organizer, "persistent", side_effect=RuntimeError("busy")):
            self.reinstall(answer=1, asks=True, runs=False)
        self.reinstall(answer=None, asks=False, runs=True)

    def test_unreadable_dependency_stops_a_previously_approved_run(self):
        self.approve()
        read = Path.open

        def busy(path, *args, **kwargs):
            if path == self.dependency:
                raise PermissionError("busy")
            return read(path, *args, **kwargs)

        with mock.patch.object(Path, "open", busy):
            self.reinstall(answer=0, asks=False, runs=False)
        self.reinstall(answer=None, asks=False, runs=True)

    def test_unverifiable_file_attributes_stop_a_previously_approved_run(self):
        self.approve()
        inspect = Path.lstat

        def redirected(path, *args, **kwargs):
            info = inspect(path, *args, **kwargs)
            if path == self.dependency:
                return SimpleNamespace(
                    st_mode=info.st_mode, st_file_attributes=stat.FILE_ATTRIBUTE_REPARSE_POINT
                )
            return info

        with mock.patch.object(Path, "lstat", redirected):
            self.reinstall(answer=0, asks=False, runs=False)
        self.reinstall(answer=None, asks=False, runs=True)

    def test_manual_tools_button_does_not_authorize_an_automatic_run(self):
        tool, diagnose = reforged_ui_tool.createPlugins()
        self.assertTrue(tool.init(self.organizer))
        with quiet_ui(reforged_ui_tool, reforged_ui, answer=0), mock.patch.object(diagnose, "_invalidate"):
            tool.display()
        self.starts.assert_called_once()
        self.assertFalse(self.stored())
        self.reinstall(answer=1, asks=True, runs=False)

    def test_unverified_package_leaves_in_place_images_untouched(self):
        # A mod installed with its original layout keeps its pictures where
        # Gideon writes. Restore those if verification cancels their rebuild.
        original_layout = self.root / "mod"
        (self.root / reforged_ui.ToolsDirectory).rename(original_layout)
        images = original_layout / "menu" / "hi"
        images.mkdir()
        for name in reforged_ui.SoloFiles:
            (images / name).write_text("existing picture", encoding="utf-8")
        with quiet_ui(reforged_ui) as box, mock.patch.object(reforged_ui, "gideon_hash", return_value=None):
            self.assertFalse(reforged_ui.create_images(None, self.name, self.root, self.game_dir, self.organizer))
        self.starts.assert_not_called()
        self.assertEqual(box.shown[-1][0], "warning")
        self.assertCountEqual([path.name for path in images.iterdir()], reforged_ui.SoloFiles)
        for name in reforged_ui.SoloFiles:
            self.assertEqual((images / name).read_text(encoding="utf-8"), "existing picture")

    def test_change_during_preparation_restores_both_archives_before_launch(self):
        layout = self.root / "mod"
        (self.root / reforged_ui.ToolsDirectory).rename(layout)
        tool = reforged_ui.find_gideon(self.root)
        images = layout / "menu" / "hi"
        images.mkdir()
        for name in reforged_ui.SoloFiles:
            (images / name).write_text(name, encoding="utf-8")
        command = FakeRun.command

        def finish_update(run):
            for name in reforged_ui.SoloFiles:
                self.assertFalse((images / name).exists())
                self.assertTrue((images / (name + reforged_ui.PreviousSuffix)).is_file())
            (tool / "example.dll").write_text("new component", encoding="utf-8")
            return command(run)

        with quiet_ui(reforged_ui) as box, mock.patch.object(FakeRun, "command", finish_update):
            self.assertFalse(reforged_ui.create_images(
                None, self.name, self.root, self.game_dir, self.organizer
            ))
        self.starts.assert_not_called()
        self.assertIn("could not verify", box.shown[-1][2])
        self.assertCountEqual([path.name for path in images.iterdir()], reforged_ui.SoloFiles)
        for name in reforged_ui.SoloFiles:
            self.assertEqual((images / name).read_text(encoding="utf-8"), name)
