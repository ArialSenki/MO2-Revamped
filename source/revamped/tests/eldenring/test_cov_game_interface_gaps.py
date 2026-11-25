"""The window code's remaining branches: MO2's window with its close watcher,
windows that aren't MO2's, run buttons laid out another way, and the title
bar calls Windows refuses."""

from __future__ import annotations

import types
import unittest
from unittest import mock

from PyQt6 import sip
from PyQt6.QtWidgets import (
    QApplication, QComboBox, QHBoxLayout, QMenu, QPushButton, QVBoxLayout, QWidget,
)

from basic_games.games.eldenring import interface, programs

from fake_organizer import FakeOrganizer, appdata_folder, game_for
from test_cov_game_fakes import quiet_ui


class Base(unittest.TestCase):
    def setUp(self):
        appdata_folder()
        self.organizer = FakeOrganizer()
        self.game = game_for(self.organizer)


class StartUpWithAWindow(Base):
    def test_the_window_is_watched_and_forgotten(self):
        window = QWidget()
        self.addCleanup(sip.delete, window)
        with quiet_ui(interface), mock.patch.object(type(self.game), "_start_refined_ui_alignment"):
            self.game._initialize_elden_ring_ui(window)
        self.assertIs(self.game._main_window, window)
        self.assertIsNotNone(self.game._close_watcher)

    def test_nothing_to_align_without_windows_or_an_application(self):
        with mock.patch.object(interface, "os", types.SimpleNamespace(name="posix")):
            self.game._start_refined_ui_alignment()
        with mock.patch.object(QApplication, "instance", return_value=None):
            self.game._start_refined_ui_alignment()


class OtherWindows(Base):
    def make(self, name, with_run=True, with_menu=True):
        window = QWidget()
        self.addCleanup(sip.delete, window)
        selector = QComboBox(window)
        selector.setObjectName("executablesListBox")
        if with_run:
            run = QPushButton("Run", window)
            run.setObjectName("startButton")
            shortcut = QPushButton("Shortcut", window)
            shortcut.setObjectName("linkButton")
            if with_menu:
                shortcut.setMenu(QMenu(shortcut))
        return window

    def test_windows_that_are_not_mo2s_are_passed_over(self):
        self.make("no run button", with_run=False)
        self.make("no shortcut menu", with_menu=False)
        with quiet_ui(interface, programs), \
                mock.patch.object(type(self.game), "_set_native_title_bar") as title_bar:
            self.game._start_refined_ui_alignment()
            self.game._align_refined_main_window()
        title_bar.assert_not_called()
        self.assertTrue(self.game._refined_ui_timer.active)


class Layouts(Base):
    def build(self, layout_name, shared=True):
        window = QWidget()
        self.addCleanup(sip.delete, window)
        layout = QVBoxLayout(window)
        if layout_name:
            layout.setObjectName(layout_name)
        run = QPushButton("Run", window)
        run.setObjectName("startButton")
        shortcut = QPushButton("Shortcut", window)
        shortcut.setObjectName("linkButton")
        shortcut.setMenu(QMenu(shortcut))
        layout.addWidget(run)
        if shared:
            layout.addWidget(shortcut)
        return window, run

    def test_the_older_layout_name(self):
        window, run = self.build("verticalLayout_12")
        self.assertTrue(self.game._integrate_shortcut_menu(window, run))

    def test_a_layout_named_otherwise_is_found_by_its_buttons(self):
        window, run = self.build("somethingElse")
        self.assertTrue(self.game._integrate_shortcut_menu(window, run))

    def test_buttons_that_do_not_share_a_layout(self):
        window, run = self.build("runButtonsLayout", shared=False)
        shortcut = window.findChild(QPushButton, "linkButton")
        other = QHBoxLayout()
        other.addWidget(shortcut)
        self.assertFalse(self.game._integrate_shortcut_menu(window, run))


class TitleBar(unittest.TestCase):
    def window(self):
        return mock.Mock(winId=mock.Mock(return_value=77))

    def test_the_second_attribute_is_tried_when_the_first_is_refused(self):
        dwm = mock.MagicMock()
        dwm.DwmSetWindowAttribute.side_effect = [1, 0]
        with mock.patch("ctypes.WinDLL", return_value=dwm):
            interface.InterfaceMixin._set_native_title_bar(self.window(), True)
        self.assertEqual(dwm.DwmSetWindowAttribute.call_count, 2)

    def test_an_older_windows_is_not_an_error(self):
        with mock.patch("ctypes.WinDLL", side_effect=OSError("no dwmapi")):
            interface.InterfaceMixin._set_native_title_bar(self.window(), False)


class InitFailures(unittest.TestCase):
    def setUp(self):
        appdata_folder()
        self.organizer = FakeOrganizer()

    def new_game(self):
        from basic_games.games import game_eldenring_mo2 as module

        game = module.EldenRingMo2Game()
        self.organizer.managed = game
        return game

    def test_base_init_refused(self):
        from basic_games.basic_game import BasicGame

        game = self.new_game()
        with mock.patch.object(BasicGame, "init", return_value=False):
            self.assertFalse(game.init(self.organizer))

    def test_a_session_that_needs_recovery_is_logged_not_fatal(self):
        game = self.new_game()
        with mock.patch.object(type(game), "_recover_stale_global_save_quarantines", return_value=False), \
                mock.patch("basic_games.games.game_eldenring_mo2.qCritical") as critical:
            self.assertTrue(game.init(self.organizer))
        self.assertTrue(any("needs" in call[0][0] for call in critical.call_args_list))

    def test_launch_hooks_that_cant_be_registered(self):
        for refused in ("onAboutToRun", "onFinishedRun"):
            game = self.new_game()
            with mock.patch.object(self.organizer, refused, lambda callback: False, create=True), \
                    mock.patch("basic_games.games.game_eldenring_mo2.qCritical") as critical:
                self.assertFalse(game.init(self.organizer))
            self.assertIn("could not register", critical.call_args[0][0])

    def test_documents_folder_without_appdata(self):
        import os

        game = self.new_game()
        with mock.patch.dict(os.environ, {}, clear=False):
            os.environ.pop("APPDATA", None)
            self.assertTrue(game.documentsDirectory().absolutePath().endswith(game.SaveFolderName))
