"""Tester mode's plugin entry (mo2_revamped_tester/__init__.py) and its window
(dialog.py): the session switch, the menu action, the pages built from the
event log, and the buttons. exec() of every dialog is replaced and the
clipboard, folders and message boxes are the test's own: nothing is shown."""

from __future__ import annotations

import importlib.util
import sys
import tempfile
import unittest
from datetime import datetime, timedelta, timezone
from pathlib import Path
from unittest import mock

import mo2_revamped_info
import mobase
from PyQt6.QtCore import QCoreApplication, QEvent, Qt
from PyQt6.QtGui import QAction
from PyQt6.QtWidgets import (
    QApplication, QCheckBox, QComboBox, QLabel, QMainWindow, QMenu, QMessageBox, QPushButton,
)

import mo2_revamped_tester
from mo2_revamped_tester import checklist, dialog, events as events_module

from test_tester_recorder import Organizer as BaseOrganizer, set_session
from test_tester_report import FakeInfo

T0 = datetime(2026, 11, 24, 12, 0, tzinfo=timezone.utc)


class Organizer(BaseOrganizer):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.ready = []

    def onUserInterfaceInitialized(self, callback):
        self.ready.append(callback)
        return True

    def profilePath(self):
        return str(Path(self.base) / "profiles" / "Default")


def event(feature, result="ok", game="SkyrimSE", detail="", minutes=0):
    return events_module.make_event(feature, result, detail, game, None,
                                    T0 + timedelta(minutes=minutes))


def checklist_items(game):
    return [r.item for r in checklist.checklist_for(game.short, []) if not r.item.optional]


def pump():
    QCoreApplication.processEvents()


class PluginCase(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix="Tester ñ "))
        self.org = Organizer(base=self.root / "base")
        set_session(False, self.root / "Tester")
        self.addCleanup(set_session, False)
        self.plugin = mo2_revamped_tester.createPlugin()
        self.assertTrue(self.plugin.init(self.org))
        self.plugin._info = FakeInfo()
        self.addCleanup(lambda: None)

    def write(self, *items):
        for item in items:
            self.plugin.log.record(item["feature"], item["result"], item.get("detail", ""), item["game"],
                                   None, datetime.fromisoformat(item["time"].replace("Z", "+00:00")))


class Plugin(PluginCase):
    def test_description_of_the_tool(self):
        p = self.plugin
        self.assertEqual(p.name(), "MO2 Revamped Tester Mode")
        self.assertEqual(p.localizedName(), "Help test MO2 Revamped")
        self.assertEqual(p.version().canonicalString(), "1.0.0.0")
        self.assertTrue(p.enabledByDefault())
        self.assertEqual((p.requirements(), p.settings()), ([], []))
        self.assertTrue(p.description() and p.tooltip() and p.author())
        self.assertTrue(p.icon().isNull())

    def test_the_log_waits_for_its_folder(self):
        set_session(False)  # MO2 has not set the folder yet
        self.plugin._log = None
        log = self.plugin.log
        self.assertIsNone(log.directory)
        set_session(False, self.root / "Tester")
        again = self.plugin.log
        self.assertEqual(again.directory, self.root / "Tester")
        self.assertIs(self.plugin.recorder.log, again)
        self.assertIs(self.plugin.log, again)

    def test_session_on_and_off_is_kept_in_the_application(self):
        app = QCoreApplication.instance()
        self.plugin.set_session(True)
        self.assertTrue(app.property("revampedTesterMode"))
        names = [e["feature"] for e in self.plugin.log.read()]
        self.assertEqual(names[:2], ["session.start", "instance.capabilities"])
        start = self.plugin.log.read()[0]
        self.assertIn("1.1.0-beta.18", start["detail"])
        # on again is a no-op
        self.plugin.set_session(True)
        self.assertEqual(len(self.plugin.log.read()), 2)
        self.plugin.set_session(False)
        self.assertFalse(app.property("revampedTesterMode"))
        self.assertEqual(self.plugin.log.read()[-1]["feature"], "session.stop")
        self.plugin.set_session(False)
        self.assertEqual(len(self.plugin.log.read()), 3)

    def test_a_second_session_counts_from_zero_and_notes_the_capabilities_again(self):
        self.plugin.set_session(True)
        self.plugin.set_session(False)
        self.plugin.set_session(True)
        features = [e["feature"] for e in self.plugin.log.read()]
        self.assertEqual(features.count("instance.capabilities"), 2)

    def test_no_application_no_session(self):
        with mock.patch.object(QCoreApplication, "instance", return_value=None):
            self.plugin.set_session(True)

    def test_info_is_the_bug_reports_plugin_with_this_organizer(self):
        self.plugin._info = None
        info = self.plugin.info()
        self.assertIsInstance(info, mo2_revamped_info.Mo2RevampedInfo)
        self.assertIs(info._organizer, self.org)
        self.plugin.setParentWidget("parent")
        self.assertIs(self.plugin.info(), info)
        self.assertEqual(info._parent_widget, "parent")

    def test_display_opens_the_window_on_its_parent(self):
        with mock.patch.object(mo2_revamped_tester.dialog.TesterDialog, "exec") as run:
            self.plugin.setParentWidget(None)
            self.plugin.display()
            run.assert_called_once()


class Menu(PluginCase):
    def window(self, with_help=True, diagnostics=None):
        window = QMainWindow()
        if with_help:
            menu = QMenu("Help", window)
            menu.setObjectName("menuHelp")
            before = menu.addAction("About")
            if diagnostics is not None:
                action = QAction("Diagnostics", menu)
                action.setObjectName("mo2RevampedDiagnosticsAction")
                menu.addAction(action)
                if diagnostics == "middle":
                    menu.addAction("After")
            self.menu = menu
            self.before = before
        return window

    def names(self):
        return [a.objectName() or a.text() for a in self.menu.actions()]

    def test_the_action_goes_after_the_diagnostics_action(self):
        window = self.window(diagnostics="middle")
        self.org.ready[0](window)
        self.assertEqual(self.names(), ["About", "mo2RevampedDiagnosticsAction",
                                        "mo2RevampedTesterAction", "After"])
        # a second call leaves it as it is
        self.org.ready[0](window)
        self.assertEqual(self.names().count("mo2RevampedTesterAction"), 1)

    def test_the_action_goes_last_when_diagnostics_is_last_or_missing(self):
        for diagnostics in ("last", None):
            self.menu = None
            self.org.ready.clear()
            self.plugin.init(self.org)
            self.org.ready[-1](self.window(diagnostics=diagnostics))
            self.assertEqual(self.names()[-1], "mo2RevampedTesterAction")

    def test_without_a_help_menu_the_action_still_exists_for_the_main_window(self):
        window = self.window(with_help=False)
        self.org.ready[0](window)
        action = window.findChild(QAction, "mo2RevampedTesterAction")
        self.assertIsNotNone(action)
        self.assertEqual(action.toolTip(), self.plugin.tooltip())
        with mock.patch.object(dialog.TesterDialog, "exec") as run:
            action.trigger()
            run.assert_called_once()

    def test_a_session_that_is_on_notes_the_capabilities_when_the_window_is_ready(self):
        set_session(True, self.root / "Tester")
        self.org.ready[0](self.window())
        self.assertEqual([e["feature"] for e in self.plugin.log.read()], ["instance.capabilities"])


class WindowCase(PluginCase):
    def setUp(self):
        super().setUp()
        self.clipboard = mock.Mock()
        patcher = mock.patch.object(QApplication, "clipboard", return_value=self.clipboard)
        patcher.start()
        self.addCleanup(patcher.stop)

    def open(self, *items, session=True):
        set_session(session, self.root / "Tester")
        self.write(*items)
        win = dialog.TesterDialog(None, self.plugin)
        self.addCleanup(win.deleteLater)
        return win

    def go(self, win, row):
        win._nav.setCurrentRow(row)
        pump()

    def texts(self, win, page):
        scroll = win._pages.widget(page)
        out = []
        for label in scroll.findChildren(QLabel):
            if label.text():
                out.append(label.text())
        return "\n".join(out)

    def button(self, win, text=None, name=None):
        for b in win.findChildren(QPushButton):
            if (name and b.objectName() == name) or (text and b.text() == text):
                return b
        raise AssertionError((text, name))


class Pages(WindowCase):
    def test_five_pages_and_the_session_state(self):
        win = self.open()
        self.assertEqual(win._nav.count(), 5)
        self.assertEqual(win._pages.currentIndex(), 0)
        self.assertIn("On:", win._session_state.text())
        self.assertIn("0 events recorded", win._session_state.text())
        self.assertEqual(win._page_title.text(), "Help test MO2 Revamped")
        off = self.open(session=False)
        self.assertIn("Off.", off._session_state.text())

    def test_the_page_follows_the_selection_made_by_assistive_tools(self):
        win = self.open()
        win._nav.item(3).setSelected(True)
        pump()
        self.assertEqual(win._nav.currentRow(), 3)
        self.assertEqual(win._pages.currentIndex(), 3)
        win._show_page(99)  # out of range: stays
        self.assertEqual(win._pages.currentIndex(), 3)
        win._nav.clearSelection()
        win._selection_changed()
        self.assertEqual(win._pages.currentIndex(), 3)

    def test_the_session_switch_turns_the_session_on_and_off(self):
        win = self.open(session=False)
        switch = win.findChild(QCheckBox, "mo2RevampedTesterSwitch")
        self.assertFalse(switch.isChecked())
        switch.setChecked(True)
        pump()
        self.assertTrue(QCoreApplication.instance().property("revampedTesterMode"))
        self.assertIn("On:", win._session_state.text())
        win.findChild(QCheckBox, "mo2RevampedTesterSwitch").setChecked(False)
        pump()
        self.assertFalse(QCoreApplication.instance().property("revampedTesterMode"))
        self.assertIn("Off.", win._session_state.text())

    def test_folder_and_clear_buttons(self):
        win = self.open(event("install.fomod"))
        clear = win.findChild(QPushButton, "mo2RevampedTesterClearButton")
        self.assertTrue(clear.isEnabled())
        folder = self.button(win, "Open folder")
        with mock.patch.object(dialog.QDesktopServices, "openUrl") as open_url:
            folder.click()
            open_url.assert_called_once()
            self.assertIn("Tester", open_url.call_args[0][0].toLocalFile())
        self.assertTrue((self.root / "Tester").is_dir())
        self.plugin.log.clear()
        empty = self.open(session=False)
        self.assertFalse(empty.findChild(QPushButton, "mo2RevampedTesterClearButton").isEnabled())

    def test_no_folder_means_nothing_to_open(self):
        set_session(False)
        self.plugin._log = None
        win = dialog.TesterDialog(None, self.plugin)
        self.assertFalse(self.button(win, "Open folder").isEnabled())
        win._open_folder()  # does nothing
        self.assertIn("Not available", self.texts(win, 0))

    def test_clear_asks_first(self):
        win = self.open(event("install.fomod"), event("mod.toggle"))
        self.assertIn("2 events", win._session_state.text())
        clear = win.findChild(QPushButton, "mo2RevampedTesterClearButton")
        with mock.patch.object(QMessageBox, "question",
                               return_value=QMessageBox.StandardButton.No) as ask:
            clear.click()
            self.assertIn("2 events", ask.call_args[0][2])
        self.assertEqual(len(self.plugin.log.read()), 2)
        with mock.patch.object(QMessageBox, "question",
                               return_value=QMessageBox.StandardButton.Yes):
            win.findChild(QPushButton, "mo2RevampedTesterClearButton").click()
        self.assertEqual(self.plugin.log.read(), [])
        self.assertIn("0 events", win._session_state.text())

    def test_checklist_of_the_game_that_is_open(self):
        win = self.open(event("install.fomod", "ok"), event("mod.toggle", "failed", detail="boom ñ"))
        self.go(win, 1)
        combo = win.findChild(QComboBox, "mo2RevampedTesterGame")
        self.assertEqual(combo.currentData(), "SkyrimSE")
        text = self.texts(win, 1)
        self.assertIn("Last problem: boom ñ", text)
        self.assertIn("checks done", self.card_titles(win, 1))
        self.assertIn("For every game", self.card_titles(win, 1))

    def card_titles(self, win, page):
        return "\n".join(l.text() for l in win._pages.widget(page).findChildren(QLabel))

    def test_a_game_outside_the_list_is_added_to_the_checklist(self):
        self.org.game = mock.Mock()
        self.org.game.gameShortName.return_value = "SomeNewGame"
        win = self.open(event("install.fomod", game="SomeNewGame"))
        self.go(win, 1)
        combo = win.findChild(QComboBox, "mo2RevampedTesterGame")
        self.assertEqual(combo.itemData(0), "SomeNewGame")
        self.assertEqual(combo.currentData(), "SomeNewGame")

    def test_no_managed_game_starts_with_the_first_game_of_the_list(self):
        self.org.game = None
        win = self.open()
        self.assertEqual(win._game, checklist.GAMES[0].short)
        self.go(win, 1)
        self.assertIn("Open an instance of this game", self.texts(win, 1))

    def test_picking_another_game_rebuilds_the_checklist(self):
        win = self.open()
        self.go(win, 1)
        combo = win.findChild(QComboBox, "mo2RevampedTesterGame")
        other = next(g for g in checklist.GAMES if g.short.casefold() != "skyrimse")
        combo.setCurrentIndex(combo.findData(other.short))
        pump()
        self.assertEqual(win._game, other.short)
        self.assertEqual(win.findChild(QComboBox, "mo2RevampedTesterGame").currentData(),
                         other.short)
        win._pick_game(None)
        win._pick_game(other.short)  # the same game: nothing to do
        self.assertEqual(win._game, other.short)

    def test_all_games_page_and_its_checklist_buttons(self):
        win = self.open(event("install.fomod"))
        self.go(win, 2)
        buttons = [b for b in win._pages.widget(2).findChildren(QPushButton)
                   if b.text() == "Checklist"]
        self.assertEqual(len(buttons), len(checklist.GAMES))
        self.assertIn("Not tried yet", self.texts(win, 2))
        buttons[3].click()
        pump()
        self.assertEqual(win._nav.currentRow(), 1)
        name = buttons[3].accessibleName().removeprefix("Checklist of ")
        self.assertEqual(checklist.find_game(win._game).name, name)

    def test_games_with_problems_and_complete_games_are_described(self):
        game = checklist.find_game("SkyrimSE")
        everything = [event(feature, "ok", game=game.short)
                      for item in checklist_items(game) for feature in item.features[:1]]
        win = self.open(*everything, event("install.fomod", "failed", game="Fallout4"),
                        event("install.fomod", "ok", game="Valheim"))
        self.go(win, 2)
        text = self.texts(win, 2)
        self.assertIn("1 with problems", text)
        self.assertIn("Not tried yet", text)
        self.assertIn("checks done", text)

    def test_problems_newest_first_with_every_kind_of_time(self):
        win = self.open(
            event("install.fomod", "failed", detail="first", minutes=1),
            event("mod.toggle", "warning", detail="second", minutes=2),
            event("mod.move", "failed", game="NotAGame", detail="third", minutes=3),
            event("mod.move", "failed", game="", detail="fourth", minutes=4),
        )
        # a time MO2 could not write properly
        win._plugin.log.record("x.y", "warning", "bad time")
        raw = self.root / "Tester" / "events.jsonl"
        with raw.open("ab") as stream:
            stream.write(b'{"feature":"a.b","result":"failed","time":"nonsense","detail":"odd"}\n')
        self.go(win, 3)
        text = self.texts(win, 3)
        self.assertIn("nonsense  odd", text)
        self.assertIn("NotAGame", text)
        self.assertIn("General", text)
        self.assertIn("first", text)

    def test_no_problems(self):
        win = self.open(event("install.fomod"))
        self.go(win, 3)
        self.assertIn("No problems recorded.", self.texts(win, 3))

    def test_the_scroll_position_stays_across_a_refresh(self):
        win = self.open(*[event("mod.move", "failed", detail=f"p{n}", minutes=n) for n in range(40)])
        win.resize(900, 300)
        self.go(win, 3)
        scroll = win._pages.currentWidget()
        scroll.verticalScrollBar().setRange(0, 500)
        scroll.verticalScrollBar().setValue(120)
        win.refresh()
        pump()
        self.assertEqual(scroll.verticalScrollBar().value(), 120)

    def test_a_window_that_comes_to_the_front_refreshes(self):
        win = self.open()
        self.assertIn("0 events", win._session_state.text())
        self.write(event("install.fomod"))
        win.event(QEvent(QEvent.Type.WindowActivate))
        pump()
        self.assertIn("1 events", win._session_state.text())

    def test_rows_use_plain_text(self):
        win = self.open(event("mod.toggle", "failed", detail="<b>bold</b>"))
        self.go(win, 3)
        labels = [l for l in win._pages.widget(3).findChildren(QLabel)
                  if "<b>bold</b>" in l.text()]
        self.assertTrue(labels)
        self.assertTrue(all(l.textFormat() == Qt.TextFormat.PlainText for l in labels))


class Report(WindowCase):
    def test_copy_text_goes_to_the_clipboard_and_the_button_comes_back(self):
        win = self.open(event("install.fomod"))
        self.go(win, 4)
        copy = win.findChild(QPushButton, "mo2RevampedTesterCopyButton")
        idle = copy.text()
        copy.click()
        self.clipboard.setText.assert_called_once()
        self.assertIn("MO2 Revamped test report", self.clipboard.setText.call_args[0][0])
        self.assertEqual(copy.text(), "Copied")
        # the page is rebuilt before the timer: the old button is gone
        win.refresh()
        with mock.patch.object(dialog, "QTimer") as timer:
            win._copy_text(win.findChild(QPushButton, "mo2RevampedTesterCopyButton"))
            restore = timer.singleShot.call_args[0][1]
        restore()
        self.assertEqual(idle, "Copy text")
        gone = mock.Mock()
        gone.text.return_value = "x"
        gone.setText.side_effect = [None, RuntimeError("deleted")]
        with mock.patch.object(dialog, "QTimer") as timer:
            win._copy_text(gone)
            timer.singleShot.call_args[0][1]()  # must not raise

    def test_create_report_shows_the_files_first(self):
        win = self.open(event("install.fomod"))
        seen = {}

        class Preview:
            def __init__(self, parent, files, save):
                seen["names"] = [name for name, _ in files]
                seen["save"] = save
                self.copy = mock.Mock()

            def setObjectName(self, name):
                seen["object"] = name

            def setWindowTitle(self, title):
                seen["title"] = title

            def findChild(self, kind, name):
                return self.copy

            def exec(self):
                seen["ran"] = True

        with mock.patch.object(mo2_revamped_info, "_ReportPreview", Preview):
            self.go(win, 4)
            win.findChild(QPushButton, "mo2RevampedTesterReportButton").click()
        self.assertTrue(seen["ran"])
        self.assertEqual(seen["names"][0], "tester/summary.md")
        self.assertEqual(seen["object"], "MO2RevampedTesterReportPreview")
        self.assertIsNone(QApplication.overrideCursor())

    def test_a_report_that_cannot_be_built_says_so_and_restores_the_cursor(self):
        win = self.open()
        info = self.plugin.info()
        info._report_failed = mock.Mock()
        with mock.patch.object(dialog.report, "build", side_effect=OSError("disk")):
            win._create_report()
        info._report_failed.assert_called_once()
        self.assertIsNone(QApplication.overrideCursor())


class Looks(unittest.TestCase):
    def test_status_texts(self):
        def result(status, ok=0, failed=0, warning=0):
            return checklist.ItemResult(item=None, status=status, ok=ok, failed=failed,
                                        warning=warning, last_problem="") \
                if "last_problem" in checklist.ItemResult.__dataclass_fields__ \
                else checklist.ItemResult(None, status, ok, failed, warning)

        self.assertEqual(dialog.status_text(result(checklist.NEVER)), "Not tried")
        self.assertEqual(dialog.status_text(result(checklist.PASSED, ok=3)), "Passed (3)")
        self.assertEqual(dialog.status_text(result(checklist.FAILED, failed=2)), "Failed (2)")
        self.assertEqual(dialog.status_text(result(checklist.WARNING, warning=1)), "Warning (1)")
        self.assertEqual(dialog.status_text(result(checklist.MIXED, 2, 1, 1)),
                         "Passed 2, problems 2")

    def test_colors_follow_the_theme(self):
        with mock.patch.object(dialog, "_dark", return_value=True):
            dark = dialog.status_color(checklist.PASSED).name()
        with mock.patch.object(dialog, "_dark", return_value=False):
            light = dialog.status_color(checklist.PASSED).name()
            self.assertNotEqual(dark, light)
            self.assertIsNone(dialog.status_color(checklist.NEVER))
            for status in (checklist.FAILED, checklist.MIXED, checklist.WARNING):
                self.assertIsNotNone(dialog.status_color(status))
        with mock.patch.object(QApplication, "instance", return_value=None):
            self.assertFalse(dialog._dark())


class WithoutFluent(unittest.TestCase):
    def test_the_window_module_loads_without_the_fluent_helpers(self):
        # a copy of the module, imported where revamped_fluent can't be
        name = "mo2_revamped_tester._dialog_without_fluent"
        spec = importlib.util.spec_from_file_location(name, dialog.__file__)
        module = importlib.util.module_from_spec(spec)
        with mock.patch.dict(sys.modules, {"revamped_fluent": None, name: module}):
            spec.loader.exec_module(module)
        self.assertIsNone(module.fluent)
        self.assertIsNotNone(dialog.fluent)


if __name__ == "__main__":
    unittest.main()
