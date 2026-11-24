"""MO2 Revamped's Tester mode: Help > Help test MO2 Revamped.

Testers turn a test session on; MO2 (testerevents.cpp) and this plugin
(recorder.py) note the features used and how they went; the window shows a
checklist per game and makes an anonymized test report. Off by default, and
nothing is ever uploaded.
"""

from __future__ import annotations

import mobase
from PyQt6.QtCore import QCoreApplication
from PyQt6.QtGui import QAction, QIcon
from PyQt6.QtWidgets import QMenu

from .events import EventLog
from .recorder import SessionRecorder, session_active, tester_directory

_TR_CONTEXT = "Mo2RevampedTester"


def _tr(text: str) -> str:
    return QCoreApplication.translate(_TR_CONTEXT, text)


class Mo2RevampedTester(mobase.IPluginTool):
    def __init__(self):
        super().__init__()
        self.organizer = None
        self._parent = None
        self._log = None
        self.recorder = None
        self._info = None
        self._action = None

    # --- mobase ------------------------------------------------------------

    def init(self, organizer: mobase.IOrganizer) -> bool:
        self.organizer = organizer
        self.recorder = SessionRecorder(organizer, self.log)
        self.recorder.hook()
        organizer.onUserInterfaceInitialized(self._ui_ready)
        return True

    def name(self) -> str:
        return "MO2 Revamped Tester Mode"

    def localizedName(self) -> str:
        return self.displayName()

    def author(self) -> str:
        return "MO2 Revamped"

    def description(self) -> str:
        return _tr("Notes which features you use and whether they work, shows a checklist "
                   "per game and makes an anonymized test report.")

    def version(self) -> mobase.VersionInfo:
        return mobase.VersionInfo(1, 0, 0, 0)

    def requirements(self):
        return []

    def settings(self) -> list[mobase.PluginSetting]:
        return []

    def enabledByDefault(self) -> bool:
        return True

    def displayName(self) -> str:
        return _tr("Help test MO2 Revamped")

    def tooltip(self) -> str:
        return _tr("Record a test session, see what to try in each game and create a test "
                   "report.")

    def icon(self) -> QIcon:
        return QIcon()

    def setParentWidget(self, widget) -> None:
        self._parent = widget

    def display(self) -> None:
        self.show_window(self._parent)

    # --- the session ---------------------------------------------------------

    @property
    def log(self) -> EventLog:
        # MO2 sets the folder before it loads the plugins; read once it's there
        if self._log is None or self._log.directory is None:
            self._log = EventLog(tester_directory(), session_active)
            if self.recorder is not None:
                self.recorder.log = self._log
        return self._log

    def set_session(self, on: bool) -> None:
        app = QCoreApplication.instance()
        if app is None or bool(app.property("revampedTesterMode")) == on:
            return
        log = self.log
        if not on:
            self.recorder.record("session.stop", "info", "test session turned off")
        # MO2 keeps it (MOApplication::event) and starts or stops its own events
        app.setProperty("revampedTesterMode", on)
        if on:
            log.reset_counts()
            self.recorder._last_caps = None
            from . import report

            facts = report.environment(self.info())
            self.recorder.record("session.start", "info",
                                 f"{facts['version']}; {facts['system']}")
            self.recorder.note_capabilities()

    def info(self):
        """The bug report's plugin code, for its anonymizer, logs and facts."""
        if self._info is None:
            import mo2_revamped_info

            self._info = mo2_revamped_info.Mo2RevampedInfo()
        self._info._organizer = self.organizer
        self._info._parent_widget = self._parent
        return self._info

    # --- the window ----------------------------------------------------------

    def _ui_ready(self, main_window) -> None:
        self._parent = main_window
        if self.log.active():
            self.recorder.note_capabilities()
        if main_window.findChild(QAction, "mo2RevampedTesterAction") is not None:
            return
        # the main window's More menu shows it through this action
        # (MainWindow, revampedTesterModeAction): it is there with or without
        # the old menu bar's Help menu
        self._action = QAction(_tr("Help test MO2 Revamped…"), main_window)
        self._action.setObjectName("mo2RevampedTesterAction")
        self._action.setToolTip(self.tooltip())
        self._action.triggered.connect(lambda _checked=False: self.show_window(main_window))
        help_menu = main_window.findChild(QMenu, "menuHelp")
        if help_menu is None:
            return
        # after "Create MO2 Revamped bug report…" when it's there
        diagnostics = next((a for a in help_menu.actions()
                            if a.objectName() == "mo2RevampedDiagnosticsAction"), None)
        actions = help_menu.actions()
        if diagnostics is not None and actions.index(diagnostics) + 1 < len(actions):
            help_menu.insertAction(actions[actions.index(diagnostics) + 1], self._action)
        else:
            help_menu.addAction(self._action)

    def show_window(self, parent) -> None:
        from .dialog import TesterDialog

        TesterDialog(parent, self).exec()


def createPlugin() -> Mo2RevampedTester:
    return Mo2RevampedTester()
