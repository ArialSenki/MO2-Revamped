"""MO2 Revamped Information (mo2_revamped_info.py): the glyph helpers, the page
list's painter, the developer taps, the plugin's answers, the entries it adds
to the Help menu, the About window's pages and links, the report's notices and
its preview. No window is shown: every exec() is replaced by a look inside."""

from __future__ import annotations

import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import mobase
from PyQt6.QtCore import QEvent, QSize, Qt
from PyQt6.QtGui import QAction, QColor, QIcon, QPainter, QPalette, QPixmap
from PyQt6.QtWidgets import (
    QApplication,
    QDialog,
    QLabel,
    QListWidget,
    QMainWindow,
    QMenu,
    QMessageBox,
    QPushButton,
    QStyleOptionViewItem,
    QToolButton,
    QWidget,
)

import mo2_revamped_info as info


class FakeGame:
    def __init__(self, short="eldenring", name="Elden Ring"):
        self._short, self._name = short, name

    def gameShortName(self):
        return self._short

    def gameName(self):
        return self._name


def organizer(game=None, profile="Default"):
    org = mock.Mock()
    org.managedGame.return_value = game
    prof = mock.Mock()
    prof.name.return_value = profile
    org.profile.return_value = prof
    return org


def plugin(game=None, **kw):
    tool = info.Mo2RevampedInfo()
    tool._organizer = organizer(game, **kw)
    return tool


class Helpers(unittest.TestCase):
    def test_named_for_nightreign(self):
        f = info._named_for_nightreign
        self.assertEqual(f("Elden Ring tools"), "Nightreign tools")
        self.assertEqual(f("l'ajout d'Elden Ring"), "l'ajout de Nightreign")
        self.assertEqual(f("l’ajout d’Elden Ring"), "l’ajout de Nightreign")
        self.assertEqual(f("sûr qu'Elden Ring"), "sûr que Nightreign")
        self.assertEqual(f("sûr qu’Elden Ring"), "sûr que Nightreign")
        self.assertEqual(f("Elden-Ring-Werkzeuge"), "Nightreign-Werkzeuge")
        self.assertEqual(f("nothing"), "nothing")

    def test_glyph_pictures_follow_the_font(self):
        with mock.patch.object(info, "_fluent", None):
            self.assertFalse(info._glyph_pictures())
        fake = mock.Mock()
        fake.has_glyph_font.return_value = False
        with mock.patch.object(info, "_fluent", fake):
            self.assertTrue(info._glyph_pictures())
        fake.has_glyph_font.return_value = True
        with mock.patch.object(info, "_fluent", fake):
            self.assertFalse(info._glyph_pictures())

    def test_theme_kind_and_accent(self):
        app = QApplication.instance()
        saved = app.palette()
        try:
            dark = QPalette(saved)
            dark.setColor(QPalette.ColorRole.Window, QColor("#101010"))
            app.setPalette(dark)
            self.assertEqual(info._theme_kind(), "dark")
            self.assertEqual(info._accent_color().name().lower(), "#4cc2ff")
            light = QPalette(saved)
            light.setColor(QPalette.ColorRole.Window, QColor("#f0f0f0"))
            app.setPalette(light)
            self.assertEqual(info._theme_kind(), "light")
            self.assertEqual(info._accent_color().name().lower(), "#005fb8")
        finally:
            app.setPalette(saved)
        with mock.patch.object(QApplication, "instance", return_value=None):
            self.assertEqual(info._theme_kind(), "light")

    def test_glyph_font(self):
        font = info._glyph_font(21)
        self.assertEqual(font.pixelSize(), 21)
        self.assertEqual(font.families(), info._GLYPH_FAMILIES)

    def test_glyph_label_with_and_without_pictures(self):
        parent = QWidget()
        # Offscreen Qt may not expose the Windows icon font.
        with mock.patch.object(info, "_glyph_pictures", return_value=False):
            label = info._glyph_label(0xE946, parent)
        self.assertEqual(label.text(), chr(0xE946))
        self.assertEqual(label.width(), 24)
        fake = mock.Mock()
        fake.has_glyph_font.return_value = False
        with mock.patch.object(info, "_fluent", fake):
            info._glyph_label(0xE946, parent)
        fake.set_glyph.assert_called_once()

    def test_glyph_icon_variants(self):
        self.assertIsInstance(info._glyph_icon(0xE946), QIcon)
        self.assertIsInstance(info._glyph_icon(0xE946, muted=True), QIcon)
        with mock.patch.object(QApplication, "instance", return_value=None):
            self.assertIsInstance(info._glyph_icon(0xE946), QIcon)
        fake = mock.Mock()
        fake.has_glyph_font.return_value = False
        pixmap = QPixmap(16, 16)
        fake.glyph_pixmap.return_value = pixmap
        with mock.patch.object(info, "_fluent", fake):
            self.assertIsInstance(info._glyph_icon(0xE946), QIcon)
        fake.glyph_pixmap.assert_called_once()


class Delegate(unittest.TestCase):
    def paint(self, state, glyph, text="Page", pictures=False):
        nav = QListWidget()
        nav.addItem(text)
        item = nav.item(0)
        item.setData(Qt.ItemDataRole.UserRole, glyph)
        delegate = info._NavigationDelegate(nav)
        option = QStyleOptionViewItem()
        option.rect = nav.visualItemRect(item)
        option.rect.setSize(QSize(232, 40))
        option.state = state
        option.palette = nav.palette()
        option.font = nav.font()
        pixmap = QPixmap(240, 44)
        painter = QPainter(pixmap)
        fake = mock.Mock()
        fake.has_glyph_font.return_value = not pictures
        with mock.patch.object(info, "_fluent", fake):
            delegate.paint(painter, option, nav.model().index(0, 0))
        painter.end()
        return delegate, fake, nav

    def test_size_hint(self):
        delegate, _, nav = self.paint(info.QStyle.StateFlag.State_None, "")
        hint = delegate.sizeHint(QStyleOptionViewItem(), nav.model().index(0, 0))
        self.assertEqual(hint.height(), info._NavigationDelegate.ItemHeight + 4)

    def test_states(self):
        flag = info.QStyle.StateFlag
        for state in (flag.State_None, flag.State_MouseOver, flag.State_Selected):
            with self.subTest(state=state):
                self.paint(state, "")

    def test_glyph_missing_and_picture(self):
        self.paint(info.QStyle.StateFlag.State_None, None)
        _, fake, _ = self.paint(info.QStyle.StateFlag.State_Selected, "", pictures=True)
        fake.draw_glyph.assert_called_once()
        _, fake, _ = self.paint(info.QStyle.StateFlag.State_None, "", pictures=True)
        fake.draw_glyph.assert_not_called()


class FakeEvent:
    """A mouse release with the timestamp of the test's choosing."""

    def __init__(self, stamp, kind=QEvent.Type.MouseButtonRelease):
        self._stamp, self._kind = stamp, kind

    def type(self):
        return self._kind

    def timestamp(self):
        return self._stamp


def release(timestamp, target):
    return FakeEvent(timestamp)


class Taps(unittest.TestCase):
    def setUp(self):
        self.app = QApplication.instance()
        self.app.setProperty("revampedDeveloperMode", None)
        self.status = QLabel()
        self.target = QLabel()
        self.taps = info._DeveloperTaps([self.target], self.status)

    def tearDown(self):
        self.app.setProperty("revampedDeveloperMode", None)

    def tap(self, stamp):
        return self.taps.eventFilter(self.target, release(stamp, self.target))

    def test_other_events_are_ignored(self):
        move = FakeEvent(1, QEvent.Type.MouseMove)
        self.assertFalse(self.taps.eventFilter(self.target, move))
        self.assertEqual(self.status.text(), "")

    def test_seven_taps(self):
        texts = []
        for n in range(1, 8):
            self.assertFalse(self.tap(n))
            texts.append(self.status.text())
        self.assertEqual(texts[0], "")
        self.assertEqual(texts[1], "")
        self.assertIn("4 more taps", texts[2])
        self.assertIn("2 more taps", texts[4])
        self.assertIn("1 more tap", texts[5])
        self.assertTrue(self.app.property("revampedDeveloperMode"))
        self.assertIn("You are now a developer", texts[6])
        self.tap(8)
        self.assertIn("already on", self.status.text())

    def test_same_click_counted_once(self):
        self.tap(5)
        self.tap(5)
        self.assertEqual(self.taps._taps, 1)

    def test_no_application(self):
        with mock.patch.object(QApplication, "instance", return_value=None):
            self.assertFalse(self.tap(1))
        self.assertEqual(self.taps._taps, 0)


class PluginAnswers(unittest.TestCase):
    def test_metadata(self):
        tool = info.Mo2RevampedInfo()
        org = mock.Mock()
        self.assertTrue(tool.init(org))
        org.onUserInterfaceInitialized.assert_called_once()
        self.assertEqual(tool.name(), "MO2 Revamped Information")
        self.assertEqual(tool.localizedName(), tool.displayName())
        self.assertEqual(tool.author(), "MO2 Revamped")
        self.assertTrue(tool.description())
        self.assertEqual(tool.version().canonicalString(), "1.0.0.0")
        self.assertEqual(tool.requirements(), [])
        self.assertEqual(tool.settings(), [])
        self.assertTrue(tool.enabledByDefault())
        self.assertTrue(tool.tooltip())
        self.assertIsInstance(tool.icon(), QIcon)

    def test_display_uses_the_parent(self):
        tool = info.Mo2RevampedInfo()
        parent = QWidget()
        tool.setParentWidget(parent)
        with mock.patch.object(tool, "_show_about") as show:
            tool.display()
        show.assert_called_once_with(parent)

    def test_managed_game_key(self):
        self.assertEqual(plugin(FakeGame("EldenRing"))._managed_game_key(), "eldenring")
        self.assertEqual(plugin(None)._managed_game_key(), "")
        broken = plugin()
        broken._organizer.managedGame.side_effect = RuntimeError("gone")
        self.assertEqual(broken._managed_game_key(), "")
        self.assertFalse(broken._has_elden_ring_tools())
        self.assertTrue(plugin(FakeGame("nightreign"))._has_elden_ring_tools())
        self.assertFalse(plugin(FakeGame("skyrimse"))._has_elden_ring_tools())

    def test_game_tr(self):
        self.assertEqual(plugin(FakeGame("nightreign"))._game_tr("Elden Ring tools"),
                         "Nightreign tools")
        self.assertEqual(plugin(FakeGame("eldenring"))._game_tr("Elden Ring tools"),
                         "Elden Ring tools")

    def test_context_text(self):
        text = plugin(FakeGame(name="Élden Ring"), profile="Perfil ñ")._context_text()
        self.assertIn("Élden Ring", text)
        self.assertIn("Perfil ñ", text)
        none = plugin(None)
        none._organizer.profile.return_value = None
        text = none._context_text()
        self.assertIn("Not detected", text)
        self.assertIn("Not selected", text)
        broken = plugin()
        broken._organizer.managedGame.side_effect = RuntimeError("x")
        broken._organizer.profile.side_effect = RuntimeError("y")
        self.assertIn("Not detected", broken._context_text())
        self.assertIn("Not selected", broken._context_text())


class MainWindow(unittest.TestCase):
    def window(self, with_menu=True, existing=()):
        window = QMainWindow()
        menu = None
        if with_menu:
            menu = QMenu(window)
            menu.setObjectName("menuHelp")
            for name in existing:
                action = QAction("old", window)
                action.setObjectName(name)
                if name == "mo2RevampedDiagnosticsAction":
                    menu.addAction(action)
        return window, menu

    def test_no_help_menu(self):
        tool = plugin()
        window, _ = self.window(False)
        tool._initialize_main_window(window)
        self.assertIs(tool._parent_widget, window)
        self.assertIsNone(tool._about_action)

    def test_entries_are_added_and_work(self):
        tool = plugin(FakeGame("eldenring"))
        window, menu = self.window()
        tool._initialize_main_window(window)
        names = [a.objectName() for a in menu.actions()]
        self.assertIn("mo2RevampedAboutAction", names)
        self.assertIn("mo2RevampedDiagnosticsAction", names)
        with mock.patch.object(tool, "_show_about") as show:
            tool._about_action.trigger()
        show.assert_called_once_with(window)
        with mock.patch.object(tool, "_create_diagnostics_bundle") as bundle:
            tool._diagnostics_action.trigger()
        bundle.assert_called_once_with(window)
        self.assertIn("Elden Ring", tool._diagnostics_action.toolTip())

    def test_other_game_tooltip(self):
        tool = plugin(FakeGame("skyrimse"))
        window, menu = self.window()
        tool._initialize_main_window(window)
        self.assertNotIn("Elden Ring", tool._diagnostics_action.toolTip())

    def test_existing_entries_are_reused(self):
        tool = plugin()
        window, menu = self.window(existing=("mo2RevampedAboutAction", "mo2RevampedDiagnosticsAction"))
        tool._initialize_main_window(window)
        self.assertEqual(tool._about_action.objectName(), "mo2RevampedAboutAction")
        self.assertEqual(tool._diagnostics_action.text(), "old")
        # nothing was added a second time
        self.assertEqual(len(menu.actions()), 1)


class About(unittest.TestCase):
    """The About window, looked at when exec() is called."""

    def run_about(self, game, inspect, versions=None):
        tool = plugin(game)
        seen = {}

        def fake_exec(dialog):
            seen["dialog"] = dialog
            inspect(dialog, tool)
            return 0

        with mock.patch.object(QDialog, "exec", fake_exec):
            if versions is not None:
                with mock.patch.object(tool, "_component_versions", return_value=versions):
                    tool._show_about(None)
            else:
                tool._show_about(None)
        return seen["dialog"]

    def test_pages_for_elden_ring(self):
        def inspect(dialog, tool):
            nav = dialog.findChild(QListWidget, "fluentNav")
            self.assertEqual(nav.count(), 4)
            texts = []
            for row in range(nav.count()):
                nav.setCurrentRow(row)
                texts.append(dialog.findChildren(QLabel))
            nav.setCurrentRow(1)
            nav.setCurrentRow(-1)
            nav.clearSelection()
            nav.item(2).setSelected(True)
            labels = " ".join(label.text() for label in dialog.findChildren(QLabel))
            self.assertIn("Native bridge", labels)
            self.assertIn("Save isolation", labels)
            self.assertIn("Mod installation", labels)
            self.assertIn("Version 9.9.9", labels)

        self.run_about(FakeGame("eldenring"), inspect, versions={
            "revamped": "9.9.9", "plugin": "1", "bridge": "2", "installer": "3",
            "saves": "4", "startup": "5", "mo2": "2.5.2", "qt": "6", "python": "3.12",
            "openssl": "3",
        })

    def test_pages_for_another_game_and_no_version(self):
        def inspect(dialog, tool):
            labels = " ".join(label.text() for label in dialog.findChildren(QLabel))
            self.assertNotIn("Native bridge", labels)
            self.assertIn("Revamped edition", labels)

        self.run_about(None, inspect, versions={
            "revamped": "", "plugin": "1", "bridge": "2", "installer": "3",
            "saves": "4", "startup": "5", "mo2": "2.5.2", "qt": "6", "python": "3.12",
            "openssl": "3",
        })

    def test_real_versions_and_buttons(self):
        opened = []

        def inspect(dialog, tool):
            for button in dialog.findChildren(QToolButton):
                if button.toolTip().endswith("GitHub") or button.toolTip().endswith("Nexus Mods"):
                    button.click()
                if button.toolTip() == "Open the licenses folder":
                    button.click()
            for button in dialog.findChildren(QPushButton):
                if button.objectName() == "mo2RevampedAboutDiagnosticsButton":
                    with mock.patch.object(tool, "_create_diagnostics_bundle") as bundle:
                        button.click()
                    bundle.assert_called_once_with(dialog)
            close = [b for b in dialog.findChildren(QPushButton) if b.text().replace("&", "") == "Close"]
            self.assertEqual(len(close), 1)
            done = []
            dialog.finished.connect(done.append)
            close[0].click()
            self.assertTrue(done)

        with mock.patch.object(info.QDesktopServices, "openUrl",
                               side_effect=lambda url: opened.append(url.toString())):
            self.run_about(FakeGame("nightreign"), inspect)
        self.assertTrue(any("nexusmods.com" in u for u in opened))
        self.assertTrue(any("github.com" in u for u in opened))

    def test_taps_on_the_version(self):
        app = QApplication.instance()
        app.setProperty("revampedDeveloperMode", None)

        def inspect(dialog, tool):
            row = [w for w in dialog.findChildren(QWidget) if w.objectName() == "fluentSettingRow"][1]
            taps = dialog.findChildren(info._DeveloperTaps)
            self.assertEqual(len(taps), 1)
            for n in range(1, 8):
                taps[0].eventFilter(row, release(100 + n, row))
            self.assertTrue(app.property("revampedDeveloperMode"))

        try:
            self.run_about(None, inspect)
        finally:
            app.setProperty("revampedDeveloperMode", None)

    def test_logo_from_files_and_licenses_folder(self):
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "resources").mkdir()
            logo = QPixmap(8, 8)
            logo.fill(QColor("red"))
            logo.save(str(Path(folder) / "resources" / "mo_icon.png"))
            (Path(folder) / "licenses").mkdir()
            with mock.patch.object(QApplication, "applicationDirPath", return_value=folder):
                self.run_about(None, lambda d, t: None)
            os.remove(Path(folder) / "resources" / "mo_icon.png")
            logo.save(str(Path(folder) / "splash.png"))
            with mock.patch.object(QApplication, "applicationDirPath", return_value=folder):
                self.run_about(None, lambda d, t: None)

    def test_logo_failure_is_ignored(self):
        with mock.patch.object(info, "QPixmap", side_effect=RuntimeError("no pixmaps")):
            # the glyph icons use QPixmap too: keep those working
            with mock.patch.object(info, "_glyph_icon", return_value=QIcon()):
                self.run_about(None, lambda d, t: None)


class Notices(unittest.TestCase):
    def test_report_notice(self):
        seen = {}

        def fake_exec(box):
            seen["name"] = box.objectName()
            seen["text"] = box.text()
            seen["info"] = box.informativeText()
            seen["ok"] = box.button(QMessageBox.StandardButton.Ok).text()
            return 0

        with mock.patch.object(QMessageBox, "exec", fake_exec):
            info.Mo2RevampedInfo._show_report_notice(None, "Obj", "Title", "Heading ñ", "Details")
        self.assertEqual(seen["name"], "Obj")
        self.assertEqual(seen["text"], "Heading ñ")
        self.assertEqual(seen["info"], "Details")
        self.assertEqual(seen["ok"], "OK")

    def test_notice_without_ok_button(self):
        with mock.patch.object(QMessageBox, "exec", return_value=0), \
                mock.patch.object(QMessageBox, "button", return_value=None):
            info.Mo2RevampedInfo._show_report_notice(None, "Obj", "T", "H", "D")


class Preview(unittest.TestCase):
    FILES = [("report.txt", "one\ntwo\n"), ("logs/a.log", "log\n")]

    def test_files_are_shown_and_buttons_work(self):
        saved = []
        dialog = info._ReportPreview(None, list(self.FILES), lambda d: saved.append(d) or True)
        self.assertEqual(dialog._text.toPlainText(), "one\ntwo\n")
        self.assertEqual(dialog._list.item(0).toolTip(), "2 lines")
        dialog._list.setCurrentRow(1)
        self.assertEqual(dialog._text.toPlainText(), "log\n")
        dialog._list.setCurrentRow(-1)
        self.assertEqual(dialog._text.toPlainText(), "log\n")
        dialog._list.clearSelection()
        dialog._list.item(0).setSelected(True)
        self.assertEqual(dialog._text.toPlainText(), "one\ntwo\n")
        buttons = {b.objectName(): b for b in dialog.findChildren(QPushButton)}
        done = []
        dialog.finished.connect(done.append)
        buttons["mo2RevampedReportSaveZipButton"].click()
        self.assertEqual(saved, [dialog])
        self.assertEqual(len(done), 1)

    def test_save_that_fails_keeps_the_window(self):
        dialog = info._ReportPreview(None, list(self.FILES), lambda d: False)
        button = dialog.findChild(QPushButton, "mo2RevampedReportSaveZipButton")
        done = []
        dialog.finished.connect(done.append)
        button.click()
        self.assertEqual(done, [])

    def test_close_button(self):
        dialog = info._ReportPreview(None, list(self.FILES), lambda d: True)
        done = []
        dialog.finished.connect(done.append)
        dialog.findChild(QPushButton, "mo2RevampedReportCloseButton").click()
        self.assertEqual(done, [0])

    def test_copy_summary_and_restore(self):
        dialog = info._ReportPreview(None, list(self.FILES), lambda d: True)
        timers = []
        with mock.patch.object(info.QtCore.QTimer, "singleShot",
                               side_effect=lambda ms, fn: timers.append((ms, fn))):
            dialog.findChild(QPushButton, "mo2RevampedReportCopyButton").click()
        self.assertEqual(QApplication.clipboard().text(), "one\ntwo\n")
        self.assertEqual(dialog._copy_button.text(), "Copied")
        self.assertEqual(timers[0][0], 2000)
        timers[0][1]()
        self.assertEqual(dialog._copy_button.text(), "Copy summary")
        # the preview closed (its button deleted) before the timer fired
        with mock.patch.object(dialog._copy_button, "setText", side_effect=RuntimeError("deleted")):
            timers[0][1]()

    def test_create_plugin(self):
        self.assertIsInstance(info.createPlugin(), info.Mo2RevampedInfo)


if __name__ == "__main__":
    unittest.main()
