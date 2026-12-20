"""The archive installer's last branches: how Reforged files are placed when a
link fails, DLL routes that cannot be resolved, glyph pictures, and the manual
window's menu, queued refresh, summary rows and window fitting."""

from __future__ import annotations

import os
import shutil
from pathlib import Path
from unittest import mock

from eldenring_mo2_archive_installer import installer as installer_module
from eldenring_mo2_archive_installer.installer import EldenRingArchiveInstaller as Installer

from harness import make_tree
import test_cov_tools_installer as base

InstallerCase = base.InstallerCase
mod_folder = base.mod_folder


class Placement(InstallerCase):
    def test_a_link_that_fails_falls_back_to_a_copy(self):
        root = mod_folder({"DLLs/reforged.dll": b"MZ"})
        layout = {"online": "_ReforgedOnline", "mod_entries": [], "natives": ["reforged.dll"]}
        with mock.patch.object(os, "link", side_effect=OSError("other drive")):
            self.assertEqual(Installer._link_reforged_release(root, layout), 0)
        target = root / "_ReforgedOnline/internals/modengine/dll/reforged.dll"
        self.assertEqual(target.read_bytes(), b"MZ")
        self.assertFalse(os.path.samefile(target, root / "DLLs/reforged.dll"))

    def test_a_dll_whose_path_cannot_be_resolved_is_skipped(self):
        root = mod_folder({"DLLs/a.dll": b"MZ", "DLLs/b.dll": b"MZ"})
        real = Path.resolve

        def resolve(path, *args, **kwargs):
            if path.name == "b.dll":
                raise OSError("gone")
            return real(path, *args, **kwargs)

        with mock.patch.object(Path, "resolve", resolve):
            self.assertEqual(Installer._collect_installed_dll_routes(root), ["DLLs/a.dll"])

    def test_a_linked_dll_is_skipped(self):
        # a symbolic link needs developer mode to make: told by name instead
        root = mod_folder({"DLLs/a.dll": b"MZ", "DLLs/link.dll": b"MZ"})
        with mock.patch.object(Path, "is_symlink", lambda path: path.name == "link.dll"):
            self.assertEqual(Installer._collect_installed_dll_routes(root), ["DLLs/a.dll"])

    def test_a_declared_dll_with_one_installed_path_ending_like_it(self):
        self.assertEqual(Installer._map_source_dll_routes(["x/e.dll"], ["DLLs/sub/x/e.dll", "DLLs/other/e.dll"]),
                         {"x/e.dll": "DLLs/sub/x/e.dll"})

    def test_duplicate_dlls_below_the_depth_limit_only(self):
        deep = "/".join(["w"] * (Installer._archive_wrapper_depth_limit + 3))
        self.assertEqual(self.installer._duplicate_dll_names(make_tree([f"{deep}/a.dll", "a.dll", "x/a.dll"])), ["a.dll"])

    def test_a_package_check_that_fails_is_no_package(self):
        asked = []

        def ask(_name, _tree, package=None):
            asked.append(package)
            self.installer._chosen_reforged_online = False
            return None

        with mock.patch("basic_games.games.game_eldenring_mo2.EldenRingModDataChecker.known_package",
                        side_effect=RuntimeError("odd")),                 mock.patch.object(self.installer, "_ask_archive_layout", side_effect=ask):
            self.installer.install(base.FakeName("Mod"), make_tree(["regulation.bin"]), "", 0)
        self.assertEqual(asked, [None])


def pictures():
    """MO2's pictures of the glyphs, as on Wine, with a stand-in for their module."""
    from PyQt6 import QtGui

    fluent = mock.Mock()
    fluent.has_glyph_font.return_value = False
    fluent.glyph_pixmap.side_effect = lambda glyph, size, color: QtGui.QPixmap(size, size)
    return fluent


class GlyphPictures(InstallerCase):
    def test_an_icon_from_a_picture(self):
        with mock.patch.object(installer_module, "_fluent", pictures()):
            self.assertTrue(installer_module._glyph_pictures())
            self.assertFalse(Installer._glyph_icon(0xE8B7).isNull())


from PyQt6 import QtCore, QtWidgets, sip  # noqa: E402


def text_buttons(dialog):
    return {button.text(): button for button in dialog.findChildren(QtWidgets.QPushButton)}


def find_item(tree, text):
    found = tree.findItems(text, QtCore.Qt.MatchFlag.MatchExactly | QtCore.Qt.MatchFlag.MatchRecursive, 0)
    assert found, text
    return found[0]


def dump(tree):
    def walk(item, depth):
        print("  " * depth + item.text(0))
        for i in range(item.childCount()):
            walk(item.child(i), depth + 1)
    for i in range(tree.topLevelItemCount()):
        walk(tree.topLevelItem(i), 0)


class WindowBase(InstallerCase):
    ARCHIVE = ["Wrap/MyMod.dll", "Wrap/readme.md", "Wrap/parts/a.dcx", "Wrap/Optional/b.dll"]

    def setUp(self):
        super().setUp()
        patcher = mock.patch.object(installer_module.QtWidgets, "QDialog", base.DrivenDialog)
        patcher.start()
        self.addCleanup(patcher.stop)
        base.DrivenDialog.hooks = []
        self.addCleanup(lambda: setattr(base.DrivenDialog, "hooks", []))
        # a queued look runs at once: no event loop here
        immediate = mock.patch.object(installer_module.QTimer, "singleShot", lambda _ms, run: run())
        immediate.start()
        self.addCleanup(immediate.stop)

    def arrange(self, hook, paths=None):
        base.DrivenDialog.hooks = [hook]
        return self.installer._ask_manual_layout(make_tree(paths or self.ARCHIVE), "My Mod", False, False, True, {})

    def press(self, dialog, text):
        # the signal, not a click: a button that is off for the selection still answers
        text_buttons(dialog)[text].clicked.emit(False)

    def select(self, tree, *items):
        tree.clearSelection()
        for item in items:
            item.setSelected(True)


class ManualWindow(WindowBase):
    def test_the_menu_and_the_notices(self):
        def hook(dialog):
            tree = dialog.findChild(QtWidgets.QTreeWidget, "archivePreviewTree")
            notice = dialog.findChild(QtWidgets.QLabel, "archiveManualNotice")
            self.select(tree, find_item(tree, "a.dcx"))
            shown = []
            with mock.patch.object(QtWidgets.QMenu, "exec",
                                   lambda menu, *_a: shown.append([a.text() for a in menu.actions()])):
                tree.customContextMenuRequested.emit(QtCore.QPoint(1, 1))
            assert shown and "Move to DLLs" in shown[0], shown
            left_out = find_item(tree, "Left out by MO2")
            assert left_out.childCount(), "nothing was left out"
            left_out.child(0).setCheckState(0, QtCore.Qt.CheckState.Checked)
            assert "Drag what you tick out" in notice.text(), notice.text()
            left_out.child(0).setCheckState(0, QtCore.Qt.CheckState.Unchecked)
            find_item(tree, "a.dcx").setText(0, "MyMod.dll")
            assert "Only one copy of a DLL" in notice.text(), notice.text()
            find_item(tree, "Optional").child(0).setText(0, "MyMod.dll")
            find_item(tree, "a.dcx") if False else None
            tree.topLevelItem(0).setText(0, "bad:name")
            assert "can't be used" in notice.text(), notice.text()
            dialog.accept()

        self.assertIsNotNone(self.arrange(hook))

    def test_a_look_after_the_window_closed_is_dropped(self):
        def hook(dialog):
            tree = dialog.findChild(QtWidgets.QTreeWidget, "archivePreviewTree")
            sip.delete(dialog.findChild(QtWidgets.QLabel, "archiveManualNotice"))
            tree.topLevelItem(0).setText(0, "renamed.dcx")
            dialog.reject()

        self.assertIsNone(self.arrange(hook, ["one.dcx"]))

    def test_two_files_in_one_place(self):
        def hook(dialog):
            tree = dialog.findChild(QtWidgets.QTreeWidget, "archivePreviewTree")
            notice = dialog.findChild(QtWidgets.QLabel, "archiveManualNotice")
            tree.topLevelItem(0).setText(0, "same.dcx")
            tree.topLevelItem(1).setText(0, "same.dcx")
            assert "same place" in notice.text(), notice.text()
            dialog.reject()

        self.assertIsNone(self.arrange(hook, ["one.dcx", "two.dcx"]))

    def test_moving_items_around(self):
        def hook(dialog):
            tree = dialog.findChild(QtWidgets.QTreeWidget, "archivePreviewTree")
            # a file out of its folder, then a folder at the top, into DLLs
            self.select(tree, find_item(tree, "a.dcx"))
            self.press(dialog, "Move to DLLs")
            self.select(tree, find_item(tree, "parts"))
            self.press(dialog, "Move to DLLs")
            # a folder that comes to one of its name there becomes one with it
            find_item(tree, "chr").setText(0, "parts")
            self.select(tree, tree.findItems("parts", QtCore.Qt.MatchFlag.MatchExactly, 0)[0])
            self.press(dialog, "Move to DLLs")
            # a file is no top; a folder inside a folder can be
            self.select(tree, find_item(tree, "regulation.bin"))
            self.press(dialog, "Use as the top")
            self.select(tree, find_item(tree, "sub"))
            self.press(dialog, "Use as the top")
            assert find_item(tree, "e.dcx").parent() is None
            dialog.accept()

        arranged = self.arrange(hook, ["parts/a.dcx", "parts/sub/e.dcx", "chr/d.dcx", "regulation.bin"])
        self.assertIsNotNone(arranged)


class SummaryWindow(WindowBase):
    """The install window: what it says of the archive and how it fits the screen."""

    def ask(self, hook, paths, package=None):
        base.DrivenDialog.hooks = [hook]
        return self.installer._ask_archive_layout("My Mod", make_tree(paths), package)

    @staticmethod
    def accept(dialog):
        base.click(dialog, "archiveLayoutChoiceButton")

    def test_notices_for_nightreign_and_the_other_seamless(self):
        def hook(dialog):
            texts = " ".join(label.text() for label in dialog.findChildren(QtWidgets.QLabel))
            assert "this instance manages Nightreign" in texts, texts
            self.accept(dialog)

        with mock.patch.object(self.installer, "_nightreign_active", return_value=True):
            self.assertIsNotNone(self.ask(hook, ["mod/regulation.bin"], "reforged"))

        def other(dialog):
            texts = " ".join(label.text() for label in dialog.findChildren(QtWidgets.QLabel))
            assert "made for the other game" in texts, texts
            self.accept(dialog)

        self.assertIsNotNone(self.ask(other, ["SeamlessCoop/nrsc.dll", "SeamlessCoop/nrsc_settings.ini"], "seamless"))

    def test_no_summary(self):
        def hook(dialog):
            labels = " ".join(label.text() for label in dialog.findChildren(QtWidgets.QLabel))
            assert "The summary isn't available" in labels, labels
            self.accept(dialog)

        with mock.patch.object(self.installer, "_layout_summary", return_value=None):
            self.assertIsNotNone(self.ask(hook, ["a.dll"]))

    def test_an_archive_with_nothing_for_the_game(self):
        empty = {key: 0 for key in ("misplaced", "game", "dlls", "dll_settings", "dlls_routed", "regulation",
                                    "online", "tools", "other", "optional", "left_out")}
        empty.update(paths=[], misplaced_in="")

        def hook(dialog):
            labels = " ".join(label.text() for label in dialog.findChildren(QtWidgets.QLabel))
            assert "No game files or DLLs found" in labels, labels
            self.accept(dialog)

        with mock.patch.object(self.installer, "_layout_summary", return_value=empty):
            self.assertIsNotNone(self.ask(hook, ["readme.txt"]))

    def test_every_row_of_the_summary(self):
        summary = {
            "paths": ["a"], "misplaced": 2, "misplaced_in": "Wrap", "game": 3, "dlls": 2, "dll_settings": 1,
            "dlls_routed": 1, "regulation": 1, "online": 4, "tools": 5, "other": 6, "optional": 7,
            "left_out": 9,
        }

        def hook(dialog):
            labels = " ".join(label.text() for label in dialog.findChildren(QtWidgets.QLabel))
            for text in ("Reforged's online version", "Gideon", "Optional extras left out", "Left out",
                         "stay inside the folder Wrap"):
                assert text in labels, (text, labels)
            self.accept(dialog)

        with mock.patch.object(self.installer, "_layout_summary", return_value=summary):
            self.assertIsNotNone(self.ask(hook, ["a.dll"]))

    def test_the_window_follows_its_content(self):
        def hook(dialog):
            base.click(dialog, "archivePreviewButton")
            dialog.move(3, 3)
            base.click(dialog, "archivePreviewButton")
            base.click(dialog, "archiveAdvancedButton")
            self.accept(dialog)

        with mock.patch.object(base.DrivenDialog, "isVisible", lambda self: True, create=True):
            self.assertIsNotNone(self.ask(hook, ["Wrap/MyMod.dll", "Wrap/parts/a.dcx"]))

    def test_no_screen_to_fit_to(self):
        def hook(dialog):
            base.click(dialog, "archivePreviewButton")
            self.accept(dialog)

        with mock.patch.object(base.DrivenDialog, "isVisible", lambda self: True, create=True),                 mock.patch.object(installer_module.QtWidgets.QApplication, "primaryScreen", staticmethod(lambda: None)):
            self.assertIsNotNone(self.ask(hook, ["Wrap/MyMod.dll"]))

    def test_glyphs_in_the_rows_as_pictures(self):
        fluent = pictures()

        def hook(dialog):
            assert fluent.set_glyph.called
            self.accept(dialog)

        with mock.patch.object(installer_module, "_fluent", fluent):
            self.assertIsNotNone(self.ask(hook, ["a.dll"]))
