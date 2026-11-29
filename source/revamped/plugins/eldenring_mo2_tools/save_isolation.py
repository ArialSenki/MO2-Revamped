"""Per-profile Elden Ring save routing and safe save-copy controls for MO2."""

from __future__ import annotations

import configparser
import ctypes
from ctypes import wintypes
from datetime import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import tempfile
import traceback
import uuid

import mobase
from PyQt6.QtCore import Q_RETURN_ARG, QCoreApplication, QMetaObject, QRectF, QSettings, QSize, QTimer, QUrl, Qt, qInfo
from PyQt6.QtGui import QColor, QDesktopServices, QFont, QFontMetrics, QIcon, QPainter, QPalette, QPixmap
from PyQt6.QtWidgets import (
    QApplication,
    QComboBox,
    QCheckBox,
    QDialog,
    QDialogButtonBox,
    QFileDialog,
    QFrame,
    QGroupBox,
    QHBoxLayout,
    QInputDialog,
    QLabel,
    QMessageBox,
    QLineEdit,
    QListWidget,
    QListWidgetItem,
    QMenu,
    QCommandLinkButton,
    QPushButton,
    QScrollArea,
    QSizePolicy,
    QStackedWidget,
    QStyle,
    QStyledItemDelegate,
    QToolButton,
    QVBoxLayout,
    QWidget,
)


# PyQt passes Qt's log functions ASCII only: a message with any other
# character (a path with an accent, a Windows error in Spanish) raised
# UnicodeEncodeError and stopped the code that logged it. Such messages go
# through Python's logging, which MO2's Python plugin writes to the same log.
import logging  # noqa: E402
import sys  # noqa: E402


_QT_LOG_CALLS: dict = {}


def _safe_qt_log(qt_function, level):
    def log(message) -> None:
        text = "" if message is None else str(message)
        caller = sys._getframe(1)
        filename, line = caller.f_code.co_filename, caller.f_lineno
        if not text.isascii():
            logging.getLogger("mo2revamped").log(
                level, f"[{os.path.basename(filename)}:{line}] {text}"
            )
            return
        # Qt logs the file and line of the code that calls it; a call compiled
        # at the caller's place keeps the log pointing there instead of here
        code = _QT_LOG_CALLS.get((filename, line))
        if code is None:
            code = compile("\n" * (line - 1) + "_qt(_text)", filename, "exec")
            _QT_LOG_CALLS[(filename, line)] = code
        exec(code, {"_qt": qt_function, "_text": text})

    return log


qInfo = _safe_qt_log(qInfo, logging.INFO)


# MO2 installs translations/revamped_<language>.qm; the source text is English.
_TR_CONTEXT = "EldenRingSaveIsolation"


def _tr(text: str) -> str:
    text = QCoreApplication.translate(_TR_CONTEXT, text)
    # the texts name Elden Ring; a Nightreign instance gets its own name
    # (looked up when called: the class is defined below this helper)
    tool = globals().get("EldenRingMo2SaveIsolation")
    # the new instance wizard speaks of the game picked there
    if tool is not None and (tool._wizard_text_game or tool._game_key) == "nightreign":
        # German joins the name with hyphens; French elides before it
        for old, new in (
            ("d'Elden Ring", "de Nightreign"),
            ("d’Elden Ring", "de Nightreign"),
            ("qu'Elden Ring", "que Nightreign"),
            ("qu’Elden Ring", "que Nightreign"),
            ("d'eldenring.exe", "de nightreign.exe"),
            ("d’eldenring.exe", "de nightreign.exe"),
            ("Elden-Ring", "Nightreign"),
            ("Elden Ring", "Nightreign"),
            ("eldenring.exe", "nightreign.exe"),
        ):
            text = text.replace(old, new)
    return text


class _ProcessEntry32W(ctypes.Structure):
    _fields_ = [
        ("dwSize", wintypes.DWORD),
        ("cntUsage", wintypes.DWORD),
        ("th32ProcessID", wintypes.DWORD),
        ("th32DefaultHeapID", ctypes.c_size_t),
        ("th32ModuleID", wintypes.DWORD),
        ("cntThreads", wintypes.DWORD),
        ("th32ParentProcessID", wintypes.DWORD),
        ("pcPriClassBase", ctypes.c_long),
        ("dwFlags", wintypes.DWORD),
        ("szExeFile", ctypes.c_wchar * 260),
    ]


def _running_process_names() -> set[str] | None:
    """The lowercased executable names of every running process, read from
    Windows directly (a few milliseconds, no console process), or None when
    the list can't be read."""
    try:
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        snapshot_fn = kernel32.CreateToolhelp32Snapshot
        snapshot_fn.argtypes = (wintypes.DWORD, wintypes.DWORD)
        snapshot_fn.restype = wintypes.HANDLE
        first = kernel32.Process32FirstW
        first.argtypes = (wintypes.HANDLE, ctypes.POINTER(_ProcessEntry32W))
        first.restype = wintypes.BOOL
        following = kernel32.Process32NextW
        following.argtypes = (wintypes.HANDLE, ctypes.POINTER(_ProcessEntry32W))
        following.restype = wintypes.BOOL
        close = kernel32.CloseHandle
        close.argtypes = (wintypes.HANDLE,)
        snapshot = snapshot_fn(0x00000002, 0)  # TH32CS_SNAPPROCESS
        if not snapshot or snapshot == wintypes.HANDLE(-1).value:
            return None
        try:
            entry = _ProcessEntry32W()
            entry.dwSize = ctypes.sizeof(_ProcessEntry32W)
            names: set[str] = set()
            ok = first(snapshot, ctypes.byref(entry))
            while ok:
                names.add(entry.szExeFile.casefold())
                ok = following(snapshot, ctypes.byref(entry))
            # the walk ends with ERROR_NO_MORE_FILES; anything else cut it short
            if ctypes.get_last_error() != 18:
                return None
            return names or None
        finally:
            close(snapshot)
    except (OSError, AttributeError, ValueError):
        return None


def _running_processes() -> list[tuple[int, str]] | None:
    """(process id, lowercased executable name) of every running process, or
    None when the list can't be read (as in the game plugin)."""
    try:
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        snapshot_fn = kernel32.CreateToolhelp32Snapshot
        snapshot_fn.argtypes = (wintypes.DWORD, wintypes.DWORD)
        snapshot_fn.restype = wintypes.HANDLE
        first = kernel32.Process32FirstW
        first.argtypes = (wintypes.HANDLE, ctypes.POINTER(_ProcessEntry32W))
        first.restype = wintypes.BOOL
        following = kernel32.Process32NextW
        following.argtypes = (wintypes.HANDLE, ctypes.POINTER(_ProcessEntry32W))
        following.restype = wintypes.BOOL
        close = kernel32.CloseHandle
        close.argtypes = (wintypes.HANDLE,)
        snapshot = snapshot_fn(0x00000002, 0)  # TH32CS_SNAPPROCESS
        if not snapshot or snapshot == wintypes.HANDLE(-1).value:
            return None
        try:
            entry = _ProcessEntry32W()
            entry.dwSize = ctypes.sizeof(_ProcessEntry32W)
            processes: list[tuple[int, str]] = []
            ok = first(snapshot, ctypes.byref(entry))
            while ok:
                processes.append((entry.th32ProcessID, entry.szExeFile.casefold()))
                ok = following(snapshot, ctypes.byref(entry))
            # the walk ends with ERROR_NO_MORE_FILES; anything else cut it short
            if ctypes.get_last_error() != 18:
                return None
            return processes or None
        finally:
            close(snapshot)
    except (OSError, AttributeError, ValueError):
        return None


def _process_image_path(pid: int) -> str | None:
    """The full path of a running process's executable, or None when Windows
    doesn't give it."""
    try:
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        open_process = kernel32.OpenProcess
        open_process.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
        open_process.restype = wintypes.HANDLE
        query = kernel32.QueryFullProcessImageNameW
        query.argtypes = (
            wintypes.HANDLE,
            wintypes.DWORD,
            wintypes.LPWSTR,
            ctypes.POINTER(wintypes.DWORD),
        )
        query.restype = wintypes.BOOL
        close = kernel32.CloseHandle
        close.argtypes = (wintypes.HANDLE,)
        handle = open_process(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION
        if not handle:
            return None
        try:
            size = wintypes.DWORD(32768)
            buffer = ctypes.create_unicode_buffer(size.value)
            if not query(handle, 0, buffer, ctypes.byref(size)):
                return None
            return buffer.value or None
        finally:
            close(handle)
    except (OSError, AttributeError, ValueError):
        return None


def _make_circular_icon(parent, object_name: str, icon_path: str, size: int = 26,
                        fallback: str = "•") -> QLabel:
    icon = QLabel(parent)
    icon.setObjectName(object_name)
    icon.setAlignment(Qt.AlignmentFlag.AlignCenter)
    icon.setFixedSize(size, size)
    pixmap = QIcon(icon_path).pixmap(max(12, size // 2), max(12, size // 2))
    if pixmap.isNull():
        icon.setText(fallback)
    else:
        icon.setPixmap(pixmap)
    return icon


def _add_circular_heading(layout, parent, text: str, title_object_name: str,
                          icon_path: str, icon_object_name: str,
                          size: int = 26, fallback: str = "•") -> QLabel:
    row = QHBoxLayout()
    row.setContentsMargins(0, 0, 0, 0)
    row.setSpacing(8)
    row.addWidget(
        _make_circular_icon(parent, icon_object_name, icon_path, size, fallback),
        0,
        Qt.AlignmentFlag.AlignVCenter,
    )
    heading = QLabel(text, parent)
    heading.setObjectName(title_object_name)
    row.addWidget(heading, 1, Qt.AlignmentFlag.AlignVCenter)
    layout.addLayout(row)
    return heading


# The pieces of MO2 Revamped's Fluent dialogs (fluentnavigation.cpp,
# fluentpanels.cpp), rebuilt for a Python dialog; the theme's global rules
# for fluentNav, fluentCard, fluentSettingRow and fluentSwitch style them.
_GLYPH_FAMILIES = ["Segoe Fluent Icons", "Segoe MDL2 Assets"]


try:
    # MO2's pictures of the glyphs (SVGs) where no icon font is installed:
    # Wine and Proton, or MO2R_GLYPH_SVG=1
    import revamped_fluent as _fluent
except ImportError:
    _fluent = None


def _glyph_pictures() -> bool:
    return _fluent is not None and not _fluent.has_glyph_font()


def _theme_kind() -> str:
    application = QApplication.instance()
    if application is not None and application.palette().window().color().lightness() < 128:
        return "dark"
    return "light"


def _accent_color() -> QColor:
    return QColor({"dark": "#4CC2FF"}.get(_theme_kind(), "#005FB8"))


# the text buttons at the end of a page's rows share one width
_ROW_BUTTON_WIDTH = 88


def _glyph_font(pixels: int) -> QFont:
    font = QFont()
    font.setFamilies(_GLYPH_FAMILIES)
    font.setPixelSize(pixels)
    return font


def _glyph_label(glyph: int, parent) -> QLabel:
    label = QLabel(chr(glyph), parent)
    label.setObjectName("instanceRowGlyph")
    label.setFont(_glyph_font(16))
    label.setFixedWidth(24)
    label.setAlignment(Qt.AlignmentFlag.AlignCenter)
    if _glyph_pictures():
        _fluent.set_glyph(label, glyph)
    return label


def _glyph_icon(glyph: int, muted: bool = False) -> QIcon:
    application = QApplication.instance()
    palette = application.palette() if application is not None else None
    color = (
        palette.color(QPalette.ColorGroup.Disabled if muted else QPalette.ColorGroup.Active,
                      QPalette.ColorRole.WindowText)
        if palette is not None
        else QColor("#808080")
    )
    if _glyph_pictures():
        return QIcon(_fluent.glyph_pixmap(glyph, 16, color))
    pixmap = QPixmap(32, 32)
    pixmap.setDevicePixelRatio(2.0)
    pixmap.fill(Qt.GlobalColor.transparent)
    painter = QPainter(pixmap)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    painter.setFont(_glyph_font(16))
    painter.setPen(color)
    painter.drawText(QRectF(0, 0, 16, 16), Qt.AlignmentFlag.AlignCenter, chr(glyph))
    painter.end()
    return QIcon(pixmap)


def _make_switch(box: QCheckBox, title: str, description: str) -> None:
    box.setText("")
    box.setAccessibleName(title)
    box.setAccessibleDescription(description)
    box.setProperty("fluentSwitch", True)
    box.setCursor(Qt.CursorShape.PointingHandCursor)
    box.style().unpolish(box)
    box.style().polish(box)


class _NavigationDelegate(QStyledItemDelegate):
    """The page list of MO2's Settings window: a soft fill under the hovered
    and selected page, an accent pill beside the selected one, a glyph and
    the page's name (the glyph is the item's UserRole data)."""

    ItemHeight = 36

    def sizeHint(self, option, index) -> QSize:
        return QSize(super().sizeHint(option, index).width(), self.ItemHeight + 4)

    def paint(self, painter, option, index) -> None:
        selected = bool(option.state & QStyle.StateFlag.State_Selected)
        hovered = bool(option.state & QStyle.StateFlag.State_MouseOver)
        text = option.palette.color(QPalette.ColorGroup.Active, QPalette.ColorRole.WindowText)
        painter.save()
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        row = QRectF(option.rect).adjusted(2, 2, -2, -2)
        alpha = 26 if selected else (15 if hovered else 0)
        if alpha:
            fill = QColor(text)
            fill.setAlpha(alpha)
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(fill)
            painter.drawRoundedRect(row, 4, 4)
        if selected:
            painter.setPen(Qt.PenStyle.NoPen)
            painter.setBrush(_accent_color())
            painter.drawRoundedRect(QRectF(row.left(), row.center().y() - 8, 3, 16), 1.5, 1.5)
        glyph = str(index.data(Qt.ItemDataRole.UserRole) or "")
        glyph_rect = QRectF(row.left() + 14, row.top(), 20, row.height())
        if glyph and _glyph_pictures():
            _fluent.draw_glyph(painter, glyph_rect, ord(glyph[0]), text)
        else:
            painter.setFont(_glyph_font(16))
            painter.setPen(text)
            painter.drawText(glyph_rect, Qt.AlignmentFlag.AlignCenter, glyph)
        # the page name in the text color: the fill and the pill left the pen off
        painter.setPen(text)
        label = QFont(option.font)
        label.setWeight(QFont.Weight.DemiBold if selected else QFont.Weight.Normal)
        painter.setFont(label)
        text_rect = row.adjusted(46, 0, -8, 0)
        painter.drawText(
            text_rect,
            Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignLeft,
            QFontMetrics(label).elidedText(
                str(index.data() or ""), Qt.TextElideMode.ElideRight, int(text_rect.width())
            ),
        )
        painter.restore()

# Shared with the game plugin (game_eldenring_mo2.py): the executables that
# start the game, the ones that run outside MO2's VFS by default, and the
# instance file that keeps the methods chosen by hand.
_GAME_LAUNCHERS = frozenset(
    {
        "eldenring.exe",
        "nightreign.exe",
        "start_protected_game.exe",
        # ELDEN RING Reforged's own launcher (its online mode)
        "reforgedlauncher.exe",
    }
)
# Easy Anti-Cheat's launcher: every EAC game has one of this name, so only
# the one inside the managed game's folder counts as this game's
_ANTI_CHEAT_LAUNCHER = "start_protected_game.exe"
_AUTO_SWAP_LAUNCHERS = frozenset(
    {
        "reforgedlauncher.exe",
    }
)
_LAUNCH_METHODS_FILENAME = "eldenring_mo2_launch_methods.json"


# The names that differ between the games this tool serves. "stem" is the
# save's file name without extension (ER0000.sl2, NR0000.co2...).
_GAMES = {
    "eldenring": {
        "process": "eldenring.exe",
        "save_dir": "EldenRing",
        "stem": "ER0000",
        "shared": "Elden Ring Shared Saves",
        "global_backups": "Elden Ring Global Save Backups",
        "scope": "",
        "button": "elden ring",
        # the programs that start this game (the game plugin's GameLaunchers)
        "launchers": frozenset({"eldenring.exe", _ANTI_CHEAT_LAUNCHER, "reforgedlauncher.exe"}),
    },
    "nightreign": {
        "process": "nightreign.exe",
        "save_dir": "Nightreign",
        "stem": "NR0000",
        "shared": "Nightreign Shared Saves",
        "global_backups": "Nightreign Global Save Backups",
        "scope": "|nightreign",
        "button": "nightreign",
        "launchers": frozenset({"nightreign.exe", _ANTI_CHEAT_LAUNCHER}),
    },
}


def _game() -> dict:
    return _GAMES[EldenRingMo2SaveIsolation._game_key]


def _keep_menu_path(text: str) -> str:
    """"Tools > Save isolation" stays on one line when the text wraps."""
    return re.sub(r" > (\S+) (\S+)", "\u00a0>\u00a0\\1\u00a0\\2", text)


def _trs(text: str) -> str:
    # a translated text that names the Elden Ring save file, for this game
    tool = EldenRingMo2SaveIsolation
    return _tr(text).replace("ER0000", _GAMES[tool._wizard_text_game or tool._game_key]["stem"])


class EldenRingMo2SaveIsolation(mobase.IPluginTool):
    ConfigFilename = "eldenring_mo2_saves.ini"
    ProfileIsolated = "profile"
    InstanceShared = "instance_shared"
    GlobalShared = "global"
    CreateInstanceCardName = "eldenRingSaveModeCard"
    PendingModesFilename = "pending_instance_modes.json"
    # the managed game's key in _GAMES, set when the instance is known
    _game_key = "eldenring"
    # the game picked in an open new instance wizard, for its texts only
    _wizard_text_game: str | None = None
    # this MO2 instance's folder, for the instance-shared saves
    _path_instance_base: Path | None = None
    CreateInstanceSaveCopyCheckboxName = "eldenRingCreateInstanceSaveCopy"
    CreateInstanceSaveSourceComboName = "eldenRingCreateInstanceSaveSource"
    CreateInstanceSaveStatusName = "eldenRingCreateInstanceSaveStatus"
    CreateInstanceGameSaveProfileCheckboxName = "eldenRingCreateInstanceGameSaveProfile"
    CreateInstanceGameSaveProfileNameEditName = "eldenRingCreateInstanceGameSaveProfileName"
    CreateInstanceGameSaveProfileNoteName = "eldenRingCreateInstanceGameSaveProfileNote"
    SaveProfilesDirectoryName = "save_profiles"
    # the save types a new instance can start from: the game's own, Seamless
    # Co-op's, Convergence's and ELDEN RING Reforged's; each keeps its
    # extension when copied
    StartingSaveSuffixes = (".sl2", ".co2", ".cnv", ".err")
    ProfileSaveProfileKey = "profile_save_profile"
    InstanceSaveProfileKey = "instance_save_profile"

    @staticmethod
    def mode_description(mode) -> str:
        # Translated on each call: the translator is not loaded yet when the class is defined.
        return {
            EldenRingMo2SaveIsolation.ProfileIsolated: _tr("Separate saves for each MO2 profile. Recommended for modded play."),
            EldenRingMo2SaveIsolation.InstanceShared: _tr("Share modded saves across profiles in this MO2 instance."),
            EldenRingMo2SaveIsolation.GlobalShared: _tr("Use the Steam save in Roaming. This shares saves outside MO2."),
        }.get(mode, "")

    def __init__(self):
        super().__init__()
        self.__organizer = None
        self.__parent_widget = None
        self.__refreshing_dialogs = False
        self.__pending_error_reported = set()
        self.__pending_wait_reported = set()
        self.__pending_applied_paths = set()
        self.__pending_cleanup_failed_paths = set()

    def init(self, organizer: mobase.IOrganizer) -> bool:
        self.__organizer = organizer
        try:
            base = organizer.basePath()
            EldenRingMo2SaveIsolation._path_instance_base = Path(base) if base else None
        except (AttributeError, RuntimeError, TypeError):
            pass
        # Plugin init is called while MO2 is discovering plugins, including in
        # non-Elden-Ring instances. Defer UI hooks until the managed game is
        # known. Profile changes are event-driven so queued choices can be
        # applied without polling the widget tree.
        organizer.onUserInterfaceInitialized(self._initialize_for_managed_game)
        organizer.onProfileChanged(self._on_profile_changed)
        return True

    def _on_profile_changed(self, _old_profile, _new_profile) -> None:
        if self._active_instance_is_elden_ring():
            QTimer.singleShot(0, self._apply_pending_mode_to_active_profile)

    def _initialize_for_managed_game(self, _main_window) -> None:
        if not self._active_instance_is_elden_ring():
            return

        application = QApplication.instance()
        if application is not None:
            # one call per window that takes the focus: an event filter on the
            # application would run Python for every Qt event of the program
            application.focusWindowChanged.connect(self._on_focus_window_changed)
            # Handle any dialogs already visible when the plugin finishes loading.
            QTimer.singleShot(0, self._refresh_mo2_dialogs)
        qInfo("Elden Ring MO2: save isolation alpha.85 initialized.")

    def _request_mo2_restart(self) -> None:
        main_window = self.__parent_widget
        # PyQt6's invokeMethod returns None for a void slot and raises when
        # MO2 has no such slot
        try:
            accepted = main_window is not None and QMetaObject.invokeMethod(
                main_window,
                "requestRestartFromPlugin",
                Qt.ConnectionType.QueuedConnection,
            ) is not False
        except (RuntimeError, TypeError):
            accepted = False
        if not accepted:
            qInfo(
                "Elden Ring MO2 Save Isolation: MO2 restart request was not "
                "accepted; the saved route needs a manual restart."
            )
            self._show_notice(
                main_window,
                _tr("Restart unavailable"),
                _tr("The save route is saved, but MO2 could not start its restart. "
                "Restart MO2 manually before launching Elden Ring."),
                "warning",
            )

    def _on_focus_window_changed(self, _window) -> None:
        target = QApplication.activeWindow()
        if (
            not isinstance(target, QDialog)
            or self.__refreshing_dialogs
            or target.property("eldenringMo2DialogRefreshed")
        ):
            return
        target.setProperty("eldenringMo2DialogRefreshed", True)
        # Run after Qt has completed this dialog's first layout pass; only this
        # dialog needs it, not every top-level widget.
        QTimer.singleShot(0, lambda: self._refresh_mo2_dialogs(target))

    def name(self) -> str:
        return "Elden Ring MO2 Save Isolation"

    def localizedName(self) -> str:
        # Settings > Plugins lists it by the name its menu shows
        return self.displayName()

    def author(self) -> str:
        return "MO2 Revamped"

    def description(self) -> str:
        return (
            _tr("Choose Elden Ring save routes and named game save profiles, inspect "
            "the active save path, and import or transfer .sl2 saves.")
        )

    def version(self) -> mobase.VersionInfo:
        return mobase.VersionInfo(0, 5, 0, 85)

    def requirements(self):
        return [mobase.PluginRequirementFactory.gameDependency({"ELDEN RING", "ELDEN RING NIGHTREIGN"})]

    def settings(self) -> list[mobase.PluginSetting]:
        return []

    def enabledByDefault(self) -> bool:
        return True

    def displayName(self) -> str:
        return _tr("Save isolation")

    def tooltip(self) -> str:
        return _tr("Select the Elden Ring save route and named game save for this profile.")

    def icon(self) -> QIcon:
        return QIcon()

    def setParentWidget(self, widget) -> None:
        self.__parent_widget = widget

    def _show_notice(
        self, parent, title: str, message: str, kind: str = "info"
    ) -> None:
        # MO2 gives every message box the shape of its Fluent dialogs
        icon = {
            "warning": QMessageBox.Icon.Warning,
            "error": QMessageBox.Icon.Critical,
            # like MO2's other help windows: a heading and text, no icon
            "help": QMessageBox.Icon.NoIcon,
        }.get(kind, QMessageBox.Icon.Information)
        box = QMessageBox(
            icon, title, message,
            QMessageBox.StandardButton.NoButton if kind == "help" else QMessageBox.StandardButton.Ok,
            parent or self.__parent_widget,
        )
        if kind == "help":
            # MO2's other help windows close with a button of that name
            box.setDefaultButton(box.addButton(_tr("Close"), QMessageBox.ButtonRole.AcceptRole))
        box.setTextFormat(Qt.TextFormat.PlainText)
        box.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        if kind == "help":
            # the width of the other help dialogs
            box.setProperty("fluentTextWidth", 472)
        box.exec()

    def _ask_confirmation(
        self,
        parent,
        title: str,
        message: str,
        accept_text: str,
        reject_text: str,
        kind: str = "warning",
        default_accept: bool = True,
    ) -> bool:
        icon = {
            "info": QMessageBox.Icon.Information,
            "error": QMessageBox.Icon.Critical,
        }.get(kind, QMessageBox.Icon.Warning)
        box = QMessageBox(
            icon, title, message, QMessageBox.StandardButton.NoButton,
            parent or self.__parent_widget,
        )
        box.setTextFormat(Qt.TextFormat.PlainText)
        box.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)
        accept_button = box.addButton(accept_text, QMessageBox.ButtonRole.AcceptRole)
        reject_button = box.addButton(reject_text, QMessageBox.ButtonRole.RejectRole)
        box.setDefaultButton(accept_button if default_accept else reject_button)
        box.setEscapeButton(reject_button)
        box.exec()
        return box.clickedButton() is accept_button

    def _dialog_ui_enabled(self) -> bool:
        return self._active_instance_is_elden_ring()

    @staticmethod
    def _dialog_mode_card(
        parent,
        object_name: str,
        title: str | None = None,
    ):
        # translated when the card is made, not once when the plugin loads
        if title is None:
            title = _tr("Elden Ring profile options")
        card = QGroupBox(title, parent)
        card.setObjectName(object_name)
        layout = QVBoxLayout(card)
        layout.setContentsMargins(12, 10, 12, 10)
        layout.setSpacing(7)

        mode_combo = QComboBox(card)
        mode_combo.setObjectName(f"{object_name}_mode")
        mode_combo.setMaxVisibleItems(8)
        mode_combo.view().setMinimumWidth(max(320, mode_combo.width()))
        selection_row = QHBoxLayout()
        selection_row.setSpacing(8)
        selection_row.addWidget(QLabel(_tr("Save mode"), card))
        mode_combo.setMinimumContentsLength(24)
        mode_combo.setSizeAdjustPolicy(
            QComboBox.SizeAdjustPolicy.AdjustToMinimumContentsLengthWithIcon
        )
        selection_row.addWidget(mode_combo, 1)
        layout.addLayout(selection_row)

        choices = (
            (EldenRingMo2SaveIsolation.ProfileIsolated, _tr("Separate saves per MO2 profile")),
            (EldenRingMo2SaveIsolation.InstanceShared, _tr("Share modded saves in this instance")),
            (EldenRingMo2SaveIsolation.GlobalShared, _tr("Use the global Steam save")),
        )
        for mode, title in choices:
            mode_combo.addItem(title, mode)

        detail = QLabel(card)
        detail.setObjectName(f"{object_name}_description")
        detail.setWordWrap(True)
        detail.setContentsMargins(4, 0, 4, 0)
        layout.addWidget(detail)

        status = QLabel(card)
        status.setObjectName(f"{object_name}_status")
        status.setWordWrap(True)
        layout.addWidget(status)

        def update_description(index: int) -> None:
            mode = mode_combo.itemData(index)
            detail.setText(EldenRingMo2SaveIsolation.mode_description(mode))

        mode_combo.currentIndexChanged.connect(update_description)
        update_description(mode_combo.currentIndex())
        return card, mode_combo, detail, status, None

    @staticmethod
    def _select_dialog_mode(mode_combo, mode: str) -> None:
        index = mode_combo.findData(mode)
        if index < 0:
            index = mode_combo.findData(EldenRingMo2SaveIsolation.ProfileIsolated)
        mode_combo.blockSignals(True)
        mode_combo.setCurrentIndex(index)
        mode_combo.blockSignals(False)
        detail = mode_combo.parentWidget().findChild(
            QLabel, f"{mode_combo.objectName().removesuffix('_mode')}_description"
        )
        if detail is not None:
            detail.setText(
                EldenRingMo2SaveIsolation.mode_description(mode_combo.currentData())
            )

    @staticmethod
    def _hide_native_checkbox(checkbox) -> None:
        if checkbox is None:
            return
        checkbox.setProperty("_eldenRingSaveUiHidden", True)
        checkbox.hide()

    @classmethod
    def _set_create_checkbox(cls, checkbox, checked: bool) -> None:
        if checkbox is None:
            return
        if checkbox.property("_eldenRingSaveUiOriginalChecked") is None:
            checkbox.setProperty(
                "_eldenRingSaveUiOriginalChecked", checkbox.isChecked()
            )
        checkbox.setChecked(checked)
        cls._hide_native_checkbox(checkbox)

    def _hide_create_instance_options(
        self, dialog, save_checkbox, selected_mode: str
    ) -> None:
        self._set_create_checkbox(
            save_checkbox, selected_mode != self.GlobalShared
        )
        self._set_create_checkbox(
            dialog.findChild(QCheckBox, "profileInisCheckbox"), False
        )
        self._set_create_checkbox(
            dialog.findChild(QCheckBox, "archiveInvalidationCheckbox"), False
        )

    @staticmethod
    def _profile_route_id(profile_directory: Path) -> str:
        return "profile:" + os.path.normcase(os.path.abspath(str(profile_directory)))

    @classmethod
    def _save_transfer_routes(
        cls, current_profile_directory: Path
    ) -> tuple[list[tuple[str, str, Path]], str]:
        profiles_root = current_profile_directory.parent
        try:
            profile_directories = [
                entry
                for entry in profiles_root.iterdir()
                if entry.is_dir() and (entry / "modlist.txt").is_file()
            ]
        except OSError:
            profile_directories = []

        current_id = cls._profile_route_id(current_profile_directory)
        if all(
            cls._profile_route_id(path) != current_id for path in profile_directories
        ):
            profile_directories.append(current_profile_directory)
        profile_directories.sort(
            key=lambda path: (
                path.name.casefold() != current_profile_directory.name.casefold(),
                path.name.casefold(),
            )
        )

        routes = []
        for profile_directory in profile_directories:
            profile_route = cls._profile_route_id(profile_directory)
            routes.append(
                (
                    _tr("MO2 profile saves — {profile} (standard)").format(profile=profile_directory.name),
                    profile_route,
                    profile_directory / "saves",
                )
            )
            for profile_id, profile_name in cls._read_named_save_profiles(
                profile_directory, cls.ProfileIsolated
            ):
                routes.append(
                    (
                        _tr("MO2 game save profile — {profile}: {save}").format(profile=profile_directory.name, save=profile_name),
                        f"{profile_route}:save:{profile_id}",
                        profile_directory / cls.SaveProfilesDirectoryName / profile_id,
                    )
                )

        shared_root = cls._instance_shared_directory_from_path(current_profile_directory)
        routes.append(
            (
                _tr("Shared saves for this MO2 instance (standard)"),
                cls.InstanceShared,
                shared_root,
            )
        )
        for profile_id, profile_name in cls._read_named_save_profiles(
            current_profile_directory, cls.InstanceShared
        ):
            routes.append(
                (
                    _tr("Shared game save profile — {save}").format(save=profile_name),
                    f"{cls.InstanceShared}:save:{profile_id}",
                    shared_root / cls.SaveProfilesDirectoryName / profile_id,
                )
            )
        routes.append(
            (
                _tr("Global Elden Ring / Steam saves"),
                cls.GlobalShared,
                cls._global_save_directory(),
            )
        )
        return routes, current_id
    @staticmethod
    def _transfer_blocked_reason() -> str:
        process = _game()["process"]
        names = _running_process_names()
        if names is not None:
            running = process in names
        else:
            try:
                result = subprocess.run(
                    ["tasklist", "/FI", f"IMAGENAME eq {process}", "/FO", "CSV", "/NH"],
                    capture_output=True,
                    text=True,
                    encoding="utf-8",
                    errors="replace",
                    timeout=5,
                    check=False,
                    creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
                )
                running = result.returncode != 0 or any(
                    line.lstrip().casefold().startswith(f'"{process}"')
                    for line in result.stdout.splitlines()
                )
            except (OSError, subprocess.SubprocessError):
                running = True
        if running:
            return _tr("Elden Ring is running, or MO2 could not confirm that it is "
                       "closed. Close the game and try again; nothing was copied.")

        # every install's recovery folders sit together, beside the Steam
        # save folder (or beside its target on another drive), for both games
        own_recovery = EldenRingMo2SaveDiagnose._recovery_folder()
        recovery = own_recovery.parent if own_recovery is not None else None
        global_saves = os.path.normcase(
            os.path.abspath(EldenRingMo2SaveIsolation._global_save_directory())
        )

        def hides_this_game(session: Path) -> bool:
            # a session still hiding account folders is pending; one that only
            # kept unrouted output for review (beside its record and lock
            # file) is not, nor one that hid the other game's saves. A swap not
            # yet returned is pending with no folder at all: an empty Steam folder
            if not session.is_dir():
                return False
            hides_folders = any(
                child.is_dir() and child.name != "unrouted-global"
                for child in session.iterdir()
            )
            try:
                manifest = json.loads((session / "session.json").read_text(encoding="utf-8"))
                hidden_from = str(manifest.get("global_save_root", ""))
                swap = manifest.get("swap")
            except (OSError, UnicodeError, ValueError, AttributeError):
                return hides_folders
            if not hides_folders and not (isinstance(swap, dict) and not swap.get("returned")):
                return False
            return not hidden_from or os.path.normcase(os.path.abspath(hidden_from)) == global_saves

        try:
            pending = recovery is not None and recovery.is_dir() and any(
                hides_this_game(session)
                for instance in recovery.iterdir()
                if instance.is_dir()
                for session in instance.iterdir()
            )
        except OSError:
            pending = True
        if pending:
            return _tr("The Steam saves of an earlier launch are still waiting to be "
                       "restored. Start MO2 again with Elden Ring closed so it can "
                       "restore them, then copy the save; nothing was copied.")
        return ""

    @staticmethod
    def _is_reparse_point(path: Path) -> bool:
        try:
            item_stat = os.lstat(path)
        except OSError:
            return False
        reparse_flag = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x400)
        return bool(
            getattr(item_stat, "st_file_attributes", 0) & reparse_flag
        ) or stat.S_ISLNK(item_stat.st_mode)

    @classmethod
    def _list_transferable_saves(
        cls, root: Path, suffixes: tuple[str, ...] = (".sl2",)
    ) -> list[Path]:
        if not root.is_dir():
            return []

        saves = []
        seen = set()
        for current, directories, filenames in os.walk(root, followlinks=False):
            current_path = Path(current)
            # the game reads <account>/ER0000.* (or loose files in the root);
            # deeper files belong to named save profiles or backups kept
            # inside the shared route, which are routes of their own
            if current_path != root:
                directories[:] = []
            directories[:] = [
                name
                for name in directories
                if not cls._is_reparse_point(current_path / name)
                and name.casefold() != cls.SaveProfilesDirectoryName
                # Reforged's online saves: a route inside the route
                and name.casefold() != cls._ReforgedOnlineSavesFolder
                and not name.startswith(".")
            ]
            for filename in filenames:
                if Path(filename).suffix.casefold() not in suffixes:
                    continue
                save_path = current_path / filename
                if cls._is_reparse_point(save_path):
                    continue
                try:
                    if not stat.S_ISREG(os.lstat(save_path).st_mode):
                        continue
                    key = os.path.normcase(os.path.abspath(str(save_path)))
                except OSError:
                    continue
                if key in seen:
                    continue
                seen.add(key)
                saves.append(save_path)

        try:
            saves.sort(key=lambda path: path.relative_to(root).as_posix().casefold())
        except ValueError:
            saves.sort(key=lambda path: str(path).casefold())
        return saves

    def _known_save_suffixes(self) -> tuple[str, ...]:
        """The saves of the game and its mods, including those of a mod with an
        extension of its own (alt-saves, a custom one in Seamless Co-op)."""
        suffixes = [".sl2", ".co2", ".cnv", ".err"]
        try:
            for save_format in self._detect_save_formats():
                suffix = "." + str(save_format.get("extension", "")).lstrip(".").casefold()
                if suffix != "." and suffix not in suffixes:
                    suffixes.append(suffix)
        except (AttributeError, OSError, RuntimeError, ValueError):
            pass
        return tuple(suffixes)

    def _export_all_saves(self, parent) -> None:
        """Copy the saves of every route of this instance and Steam's to a folder."""
        # also while Steam's saves are still set aside: the export would miss them
        blocked = self._transfer_blocked_reason()
        if blocked:
            self._show_notice(parent, _tr("Close Elden Ring first"), blocked, "warning")
            return
        chosen = QFileDialog.getExistingDirectory(parent, _tr("Export all my saves"))
        if not chosen:
            return
        # the game may have been started while the folder was being chosen
        blocked = self._transfer_blocked_reason()
        if blocked:
            self._show_notice(parent, _tr("Close Elden Ring first"), blocked, "warning")
            return
        suffixes = self._known_save_suffixes() + (".bak",)
        sources = self._create_instance_save_sources(suffixes, include_online=True)
        # what a restore found in the way of the Steam saves and kept for the
        # user: it can be the newest progress, and it lives beside the Steam
        # folder, which a reinstall of Windows erases
        for folder in EldenRingMo2SaveDiagnose._set_aside_folders():
            for save_path in self._list_transferable_saves(folder, suffixes):
                relative = save_path.relative_to(folder).as_posix()
                sources.append(
                    (f"{_tr('Recovery folder (saves set aside by MO2)')} — {relative}", save_path, relative)
                )
        if not sources:
            self._show_notice(parent, _tr("Export all my saves"), _tr("No saves found."), "info")
            return

        stamp = datetime.now().strftime("%Y-%m-%d %H-%M-%S")
        root = Path(chosen) / f"{_game()['save_dir']} saves {stamp}"
        QApplication.setOverrideCursor(Qt.CursorShape.WaitCursor)
        copied, failed = 0, []
        # two routes can share a name once it is a folder's (a save profile
        # named like a route's label): each folder holds one route's saves
        route_folders: dict[tuple[str, str], str] = {}
        used_folders: set[str] = set()
        try:
            for label, source, relative in sources:
                # the label names the route, then the file inside it
                route_label = label.rsplit(" — ", 1)[0]
                parts = len(Path(relative).parts)
                route_root = source.parents[parts - 1] if parts else source.parent
                route_key = (route_label, self._normalized_path(route_root))
                route = route_folders.get(route_key)
                if route is None:
                    base = re.sub(r'[<>:"/\\|?*]+', "-", route_label).strip(" .")
                    route, number = base, 1
                    while route.casefold() in used_folders:
                        number += 1
                        route = f"{base} ({number})"
                    used_folders.add(route.casefold())
                    route_folders[route_key] = route
                destination = root / route / relative
                try:
                    destination.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy2(source, destination)
                    copied += 1
                except OSError as error:
                    failed.append(f"{source}: {error}")
        finally:
            QApplication.restoreOverrideCursor()

        if failed:
            self._show_notice(
                parent,
                _tr("Some saves could not be copied"),
                _tr("{copied} copied to {path}\n\nNot copied:\n{errors}").format(
                    copied=copied, path=root, errors="\n".join(failed[:10])
                ),
                "warning",
            )
            return
        self._show_notice(
            parent,
            _tr("Saves exported"),
            _tr("Files copied: {copied}\n{path}").format(copied=copied, path=root),
            "info",
        )
        QDesktopServices.openUrl(QUrl.fromLocalFile(str(root)))

    def _create_instance_save_sources(
        self, suffixes: tuple[str, ...] = (".sl2",), include_online: bool = False
    ) -> list[tuple[str, Path, str]]:
        """Find Elden Ring saves in Steam and this MO2 instance only."""
        discovered_roots: list[tuple[str, Path]] = []

        try:
            active_profile = self.__organizer.profile()
            if active_profile is not None and self._active_instance_is_elden_ring():
                active_profiles_root = Path(active_profile.absolutePath()).parent
                if active_profiles_root.is_dir():
                    discovered_roots.append(
                        (_tr("Current MO2 instance"), active_profiles_root)
                    )
        except (AttributeError, OSError, RuntimeError):
            pass

        sources: list[tuple[str, Path, str]] = []
        seen_files: set[str] = set()

        def add_save_files(label: str, root: Path) -> None:
            # Reforged's online saves, a route inside the route: an export takes them
            if include_online:
                online = root / self._ReforgedOnlineSavesFolder
                if online.is_dir():
                    for save_path in self._list_transferable_saves(online, suffixes):
                        sources.append(
                            (_tr("{label} (online) — {file}").format(label=label, file=save_path.name), save_path,
                             save_path.relative_to(online).as_posix())
                        )
            for save_path in self._list_transferable_saves(root, suffixes):
                try:
                    relative_path = save_path.relative_to(root)
                except ValueError:
                    continue
                file_key = self._normalized_path(save_path)
                if file_key in seen_files:
                    continue
                seen_files.add(file_key)
                display_path = str(relative_path)
                sources.append(
                    (
                        f"{label} — {display_path}",
                        save_path,
                        relative_path.as_posix(),
                    )
                )

        add_save_files(_tr("Steam / Elden Ring"), self._global_save_directory())
        discovered_roots.sort(key=lambda item: item[0].casefold())
        for instance_name, profiles_root in discovered_roots:
            display_instance = instance_name.partition(" — ")[0].strip()
            if len(display_instance) > 24:
                display_instance = display_instance[:21].rstrip() + "…"
            try:
                profile_directories = sorted(
                    (entry for entry in profiles_root.iterdir() if entry.is_dir()),
                    key=lambda entry: entry.name.casefold(),
                )
            except OSError:
                continue
            for profile_directory in profile_directories:
                display_profile = f"{profile_directory.name} ({display_instance})"
                add_save_files(
                    _tr("MO2 — {profile} / standard saves").format(profile=display_profile),
                    profile_directory / "saves",
                )
                for profile_id, profile_name in self._read_named_save_profiles(
                    profile_directory, self.ProfileIsolated
                ):
                    add_save_files(
                        _tr("MO2 — {profile} / {save_profile}").format(
                            profile=display_profile, save_profile=profile_name
                        ),
                        profile_directory / self.SaveProfilesDirectoryName / profile_id,
                    )

            shared_profile_directory = profiles_root / "__EldenRingSharedSaves__"
            shared_root = self._instance_shared_directory_from_path(
                profiles_root / "Default"
            )
            add_save_files(_tr("MO2 — {instance} / shared saves").format(instance=display_instance), shared_root)
            for profile_id, profile_name in self._read_named_save_profiles(
                shared_profile_directory, self.InstanceShared
            ):
                add_save_files(
                    _tr("MO2 — {instance} / shared / {save}").format(
                        instance=display_instance, save=profile_name
                    ),
                    shared_root / self.SaveProfilesDirectoryName / profile_id,
                )

        return sources

    def _refresh_create_instance_save_sources(self, dialog) -> None:
        card = dialog.findChild(QWidget, self.CreateInstanceCardName)
        if card is None:
            return
        # the list empties and fills again: one paint, with the final result
        card.setUpdatesEnabled(False)
        try:
            self._fill_create_instance_save_sources(dialog, card)
        finally:
            card.setUpdatesEnabled(True)

    def _fill_create_instance_save_sources(self, dialog, card) -> None:
        source_combo = card.findChild(
            QComboBox, self.CreateInstanceSaveSourceComboName
        )
        copy_checkbox = card.findChild(
            QCheckBox, self.CreateInstanceSaveCopyCheckboxName
        )
        status_label = card.findChild(QLabel, self.CreateInstanceSaveStatusName)
        if source_combo is None or copy_checkbox is None or status_label is None:
            return

        selected_data = source_combo.currentData()
        selected_source = (
            selected_data[0]
            if isinstance(selected_data, (tuple, list)) and selected_data
            else None
        )
        source_combo.blockSignals(True)
        source_combo.clear()
        # the saves found are this instance's game's: a new instance of the
        # other game (Elden Ring / Nightreign) is offered none
        target_game = self._create_dialog_game_key(dialog)
        same_game = target_game is None or target_game == EldenRingMo2SaveIsolation._game_key
        suffixes = self._create_instance_save_suffixes(dialog)
        sources = (
            self._create_instance_save_sources(suffixes) if same_game and suffixes else []
        )
        for label, source_path, relative_path in sources:
            index = source_combo.count()
            source_combo.addItem(label, (str(source_path), relative_path))
            source_combo.setItemData(
                index,
                f"{label}\n{source_path}",
                Qt.ItemDataRole.ToolTipRole,
            )
        restore_index = -1
        if selected_source:
            for index in range(source_combo.count()):
                data = source_combo.itemData(index)
                if isinstance(data, (tuple, list)) and data[0] == selected_source:
                    restore_index = index
                    break
        if restore_index >= 0:
            source_combo.setCurrentIndex(restore_index)
        source_combo.blockSignals(False)

        found_saves = source_combo.count()
        copy_checkbox.setEnabled(found_saves > 0)
        source_combo.setEnabled(found_saves > 0 and copy_checkbox.isChecked())
        if not found_saves:
            copy_checkbox.setChecked(False)
        # the sync writes the status under the switch
        self._sync_create_instance_game_save_profile_controls(dialog)

    def _create_instance_save_suffixes(self, dialog) -> tuple[str, ...]:
        """The save types turned on in the new instance dialog (.sl2 alone
        when the dialog has no such switches)."""
        card = dialog.findChild(QWidget, self.CreateInstanceCardName)
        boxes = (
            [
                box
                for box in card.findChildren(QCheckBox)
                if box.property("saveSuffix") in self.StartingSaveSuffixes
            ]
            if card is not None
            else []
        )
        if not boxes:
            return (".sl2",)
        return tuple(box.property("saveSuffix") for box in boxes if box.isChecked())

    def _on_create_instance_game_save_profile_toggled(
        self, dialog, checked: bool
    ) -> None:
        card = dialog.findChild(QWidget, self.CreateInstanceCardName)
        name_edit = (
            card.findChild(QLineEdit, self.CreateInstanceGameSaveProfileNameEditName)
            if card is not None
            else None
        )
        if checked and name_edit is not None and not name_edit.text().strip():
            name_edit.setText(self._default_save_profile_name(dialog))
            name_edit.selectAll()
        self._sync_create_instance_game_save_profile_controls(dialog)

    def _sync_create_instance_game_save_profile_controls(self, dialog) -> None:
        card = dialog.findChild(QWidget, self.CreateInstanceCardName)
        if card is None:
            return

        checkbox = card.findChild(
            QCheckBox, self.CreateInstanceGameSaveProfileCheckboxName
        )
        name_edit = card.findChild(
            QLineEdit, self.CreateInstanceGameSaveProfileNameEditName
        )
        note = card.findChild(
            QLabel, self.CreateInstanceGameSaveProfileNoteName
        )
        copy_checkbox = card.findChild(
            QCheckBox, self.CreateInstanceSaveCopyCheckboxName
        )
        source_combo = card.findChild(
            QComboBox, self.CreateInstanceSaveSourceComboName
        )
        status_label = card.findChild(QLabel, self.CreateInstanceSaveStatusName)
        if checkbox is None or name_edit is None:
            return

        mode = dialog.property("_eldenRingSaveMode")
        supports_named_profiles = mode in {
            self.ProfileIsolated,
            self.InstanceShared,
        }
        if not supports_named_profiles and checkbox.isChecked():
            checkbox.blockSignals(True)
            checkbox.setChecked(False)
            checkbox.blockSignals(False)

        checkbox.setEnabled(supports_named_profiles)
        name_edit.setEnabled(supports_named_profiles and checkbox.isChecked())

        if copy_checkbox is not None:
            # a switch: what it does is its accessible name, its row says the rest
            copy_checkbox.setAccessibleName(
                _tr("Copy an existing save into this named profile")
                if checkbox.isChecked()
                else _tr("Copy an existing save into the new instance")
            )
            # Global mode plays from the Steam folder; nothing is copied into it
            copy_checkbox.setEnabled(
                mode != self.GlobalShared
                and source_combo is not None
                and source_combo.count() > 0
            )
            if source_combo is not None:
                source_combo.setEnabled(
                    copy_checkbox.isChecked() and copy_checkbox.isEnabled()
                )

        if note is not None:
            if not supports_named_profiles:
                note.setText(
                    _tr("Named game save profiles require profile-isolated or "
                    "instance-shared saves. Global mode uses the Steam save folder.")
                )
            elif checkbox.isChecked():
                note.setText(
                    _keep_menu_path(_trs("This name appears in Tools > Save isolation. If "
                    "you choose a starting save below, it will be copied into "
                    "this named save profile. "
                    "Elden Ring loads the selected file as ER0000 with its own "
                    "extension."))
                )
            else:
                note.setText(
                    _keep_menu_path(_tr("Optional. Leave this off to use standard saves. "
                    "You can create named game save profiles later from Tools > "
                    "Save isolation."))
                )

        if status_label is not None and source_combo is not None:
            if source_combo.count():
                destination = (
                    _tr("the named game save profile")
                    if checkbox.isChecked()
                    else _tr("the new instance's standard save folder")
                )
                count = source_combo.count()
                status_label.setText(
                    (_tr("1 save found.") if count == 1
                     else _tr("{count} saves found.").format(count=count))
                    + " "
                    + _tr("The selected file will be copied to {destination} after "
                    "the new instance opens. Existing destination files are never "
                    "replaced.").format(destination=destination)
                )
            elif not self._create_instance_save_suffixes(dialog):
                status_label.setText(_tr("Turn on a save type to choose a starting save."))
            elif self._create_dialog_game_key(dialog) not in (
                None,
                EldenRingMo2SaveIsolation._game_key,
            ):
                # the search only knows the running instance's game
                status_label.setText(
                    _tr("This instance can only list saves of its own game. Once the new "
                    "instance is open, add a save from Tools > Save isolation.")
                )
            else:
                status_label.setText(
                    _tr("No saves of the chosen types were found in Steam or the "
                    "detected Elden Ring MO2 profiles.")
                )

    @staticmethod
    def _same_file_contents(first: Path, second: Path) -> bool:
        if first.stat().st_size != second.stat().st_size:
            return False
        with first.open("rb") as first_stream, second.open("rb") as second_stream:
            while True:
                first_chunk = first_stream.read(1024 * 1024)
                second_chunk = second_stream.read(1024 * 1024)
                if first_chunk != second_chunk:
                    return False
                if not first_chunk:
                    return True

    def _refresh_save_checks(self) -> None:
        diagnose = getattr(self, "_save_diagnose", None)
        if diagnose is not None:
            try:
                diagnose._invalidate()
            except (AttributeError, RuntimeError):
                pass

    def _instance_base(self) -> Path | None:
        try:
            return Path(self.__organizer.basePath())
        except (AttributeError, RuntimeError, TypeError):
            return None

    @staticmethod
    def _auto_backup_root(route_root: Path, instance_base: Path, is_global: bool) -> Path:
        # the same place the game plugin writes its automatic backups to
        if is_global:
            return instance_base / _game()["global_backups"] / "auto"
        return route_root.parent / f"{route_root.name} Backups" / "auto"

    @staticmethod
    def _backup_age_key(entry: Path) -> tuple[int, str, int]:
        # as the game plugin orders them: by when the copy was made (the names
        # use local time, which repeats an hour when summer time ends), then
        # by name with the "-N" suffix as a number
        try:
            made = entry.stat().st_mtime_ns
        except OSError:
            made = 0
        _stamp, _separator, suffix = entry.name[15:].partition("-")
        return made, entry.name[:15], int(suffix) if suffix.isdigit() else 1

    @staticmethod
    def _backup_label(backup: Path) -> str:
        try:
            stamp = datetime.strptime(backup.name[:15], "%Y%m%d-%H%M%S")
            when = stamp.strftime("%Y-%m-%d %H:%M:%S")
        except ValueError:
            when = backup.name
        files = [file for file in backup.rglob("*") if file.is_file()]
        accounts = sorted({file.relative_to(backup).parts[0] for file in files if len(file.relative_to(backup).parts) > 1})
        size = sum(file.stat().st_size for file in files)
        return _tr("{when} — {count} file(s), {size} MB, account {accounts}").format(
            when=when,
            count=len(files),
            size=f"{size / (1024 * 1024):.1f}",
            accounts=", ".join(accounts) or "—",
        )

    def _restore_backup(self, backup: Path, route_root: Path, replaced_root: Path) -> Path | None:
        """Puts a backup's saves into the route: the backup's files are copied
        beside their destinations, the route's files of the same save families
        are copied to replaced_root/<now> (also across drives), and only then
        each copy takes its place, so a route is never left without its save
        if MO2 dies halfway. If anything fails, the route goes back as it was.
        The copies take their places one file at a time: if MO2 dies during
        that step the route can hold some restored files and some old ones.
        A marker in replaced_root/<now> (RestoreMarkerName) records the step,
        with the size and hash of every file it puts in place, until it is
        over, and the restore window offers to finish it
        (_offer_to_finish_restores); every original is already in that folder.
        A rollback that can't put everything back marks it as rolled back:
        the window then only points to that folder.
        Returns the folder holding the replaced files, or None when nothing
        was replaced."""
        backup_files = [file for file in backup.rglob("*") if file.is_file()]
        if not backup_files:
            raise OSError(_tr("The backup is empty."))

        # a save and its .bak are one family (ER0000.sl2, ER0000.co2, a
        # Convergence ER0000.cnv...); only the families the backup holds are
        # replaced, in the account folders it has, so a backup of the vanilla
        # save leaves a Seamless Co-op or Convergence save where it is
        def family(name: str) -> str:
            name = name.casefold()
            return name[:-4] if name.endswith(".bak") else name

        families: dict[Path, set[str]] = {}
        for file in backup_files:
            relative = file.relative_to(backup)
            families.setdefault(relative.parent, set()).add(family(relative.name))

        stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
        replaced = replaced_root / stamp
        suffix = 2
        while replaced.exists():
            replaced = replaced_root / f"{stamp}-{suffix}"
            suffix += 1

        staged: list[tuple[Path, Path]] = []  # (temporary copy, destination)
        saved: list[tuple[Path, Path]] = []  # (original place, copy in replaced)
        placed: list[Path] = []  # destinations that already hold a backup copy
        removed: list[tuple[Path, Path]] = []  # originals the backup has no file for
        marker: Path | None = None
        try:
            for file in backup_files:
                destination = route_root / file.relative_to(backup)
                destination.parent.mkdir(parents=True, exist_ok=True)
                temporary = destination.with_name(f".{destination.name}.restoring")
                shutil.copy2(file, temporary)
                staged.append((temporary, destination))

            for account, account_families in families.items():
                folder = route_root / account
                if not folder.is_dir():
                    continue  # pragma: no cover  # every account folder was created with the staged copies above
                for current in list(folder.iterdir()):
                    if (
                        current.is_file()
                        and not self._is_reparse_point(current)
                        and current.name.casefold().startswith(_game()["stem"].casefold() + ".")
                        and family(current.name) in account_families
                    ):
                        target = replaced / account / current.name
                        target.parent.mkdir(parents=True, exist_ok=True)
                        shutil.copy2(current, target)
                        saved.append((current, target))

            # from here the route changes file by file: the marker says what
            # the step does, so an MO2 that dies halfway can finish it later
            destination_keys = {os.path.normcase(str(destination)) for _temporary, destination in staged}
            marker = self._write_restore_marker(
                replaced,
                route_root,
                staged,
                [
                    (original, target)
                    for original, target in saved
                    if os.path.normcase(str(original)) not in destination_keys
                ],
            )
            for temporary, destination in staged:
                os.replace(temporary, destination)
                placed.append(destination)
            staged = []

            # a file of a restored family the backup doesn't have (its .bak):
            # it belongs to the save just replaced, and its copy is in replaced
            placed_keys = {os.path.normcase(str(path)) for path in placed}
            for original, target in saved:
                if os.path.normcase(str(original)) not in placed_keys:
                    original.unlink()
                    removed.append((original, target))
            # the step is over: the route holds the backup, all of it
            self._remove_restore_marker(marker, replaced if not saved else None)
        except OSError as error:
            rollback_problems = []
            for temporary, _destination in staged:
                try:
                    temporary.unlink(missing_ok=True)
                except OSError as cleanup_error:
                    rollback_problems.append(str(cleanup_error))
            # the route is never left half old, half restored
            originals = {
                os.path.normcase(str(original)): target for original, target in saved
            }
            for destination in placed:
                try:
                    saved_copy = originals.get(os.path.normcase(str(destination)))
                    if saved_copy is None:
                        destination.unlink(missing_ok=True)
                    else:
                        shutil.copy2(saved_copy, destination)
                except OSError as cleanup_error:
                    rollback_problems.append(str(cleanup_error))
            for original, target in removed:
                try:
                    shutil.copy2(target, original)
                except OSError as copy_error:
                    rollback_problems.append(str(copy_error))
            if marker is not None and not rollback_problems:
                # the route is as it was: the marker goes first, so a folder
                # the rmtree below can't fully remove never offers to finish
                try:
                    marker.unlink(missing_ok=True)
                except OSError as marker_error:
                    rollback_problems.append(str(marker_error))
            if rollback_problems:
                # the marker now says the restore was rolled back: the
                # restore window only points to the kept originals, it never
                # offers to finish a restore that was given up
                if marker is not None:
                    try:
                        self._mark_restore_rolled_back(marker)
                    except (OSError, UnicodeError, ValueError, TypeError) as marker_error:
                        qInfo(
                            "Elden Ring MO2 Save Isolation: could not mark the restore "
                            f"marker '{marker}' as rolled back: {marker_error}"
                        )
                raise OSError(
                    _tr("{error}\n\nThe route could not be put back as it was. The "
                        "saves that were set aside are in:\n{path}").format(
                        error=error, path=replaced
                    )
                ) from error
            # every original is back in the route: this folder repeats them
            shutil.rmtree(replaced, ignore_errors=True)
            raise
        return replaced if saved else None

    # in replaced/<stamp> while a restore puts its files in place
    RestoreMarkerName = ".restore-unfinished.json"

    def _write_restore_marker(
        self,
        replaced: Path,
        route_root: Path,
        staged: list[tuple[Path, Path]],
        removals: list[tuple[Path, Path]],
    ) -> Path:
        replaced.mkdir(parents=True, exist_ok=True)
        marker = replaced / self.RestoreMarkerName
        record = {
            "version": self.RestoreMarkerVersion,
            "state": "unfinished",
            "route": str(route_root),
            # (temporary copy, destination), both inside the route, with what
            # the copy holds: a step counts as done only when its destination
            # holds that
            "steps": [
                {
                    "temporary": temporary.relative_to(route_root).as_posix(),
                    "destination": destination.relative_to(route_root).as_posix(),
                    **self._file_fingerprint(temporary),
                }
                for temporary, destination in staged
            ],
            # originals the backup has no file for (an old .bak), with their
            # copy in this folder
            "remove": [
                [original.relative_to(route_root).as_posix(), target.relative_to(replaced).as_posix()]
                for original, target in removals
            ],
        }
        self._write_marker_record(marker, record)
        return marker

    RestoreMarkerVersion = 2

    @staticmethod
    def _write_marker_record(marker: Path, record: dict) -> None:
        temporary_marker = marker.with_name(f"{marker.name}.tmp")
        with temporary_marker.open("w", encoding="utf-8") as stream:
            json.dump(record, stream)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary_marker, marker)

    def _mark_restore_rolled_back(self, marker: Path) -> None:
        record = json.loads(marker.read_text(encoding="utf-8"))
        record["state"] = "rolled_back"
        self._write_marker_record(marker, record)

    @staticmethod
    def _file_fingerprint(path: Path) -> dict:
        digest = hashlib.sha256()
        with path.open("rb") as stream:
            for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(chunk)
        info = path.stat()
        return {"size": info.st_size, "mtime_ns": info.st_mtime_ns, "sha256": digest.hexdigest()}

    @classmethod
    def _matches_fingerprint(cls, path: Path, step: dict) -> bool:
        """Whether path holds the file a marker step recorded (size and hash;
        the modification time is not compared, a copy may not keep it). A
        file that can't be read counts as different."""
        try:
            if not path.is_file() or path.stat().st_size != int(step["size"]):
                return False
            return cls._file_fingerprint(path)["sha256"] == str(step["sha256"])
        except (OSError, KeyError, TypeError, ValueError):
            return False

    @staticmethod
    def _remove_restore_marker(marker: Path | None, empty_folder: Path | None) -> None:
        if marker is None:
            return
        try:
            marker.unlink(missing_ok=True)
            if empty_folder is not None:
                # nothing was replaced: only the marker had made the folder
                empty_folder.rmdir()
        except OSError as error:
            qInfo(f"Elden Ring MO2 Save Isolation: could not clear the restore marker '{marker}': {error}")

    def _interrupted_restores(self, replaced_root: Path) -> list[Path]:
        try:
            return sorted(
                folder / self.RestoreMarkerName
                for folder in replaced_root.iterdir()
                if folder.is_dir() and (folder / self.RestoreMarkerName).is_file()
            )
        except OSError:
            return []

    @staticmethod
    def _inside(root: Path, relative: str) -> Path | None:
        """root/relative, or None when relative is not a plain path inside root."""
        parts = Path(relative).parts
        # a rooted path (\x or /home/x) is not absolute on Windows, but joins
        # to the drive's root
        if not parts or Path(relative).anchor or any(part in {"", ".", ".."} for part in parts) or ":" in parts[0]:
            return None
        return root.joinpath(*parts)

    @classmethod
    def _contents_match(cls, first: Path, second: Path) -> bool:
        # a file that can't be read counts as different: nothing is touched
        try:
            return cls._same_file_contents(first, second)
        except OSError:
            return False

    def _marker_steps(self, record: dict, route_root: Path) -> list[tuple[Path, Path, dict]]:
        """(temporary copy, destination, recorded step) of a marker, both paths
        inside route_root. A marker of an older format has no recorded
        contents: its steps come with an empty record, which never matches."""
        steps = []
        if "steps" in record:
            entries = [
                (step.get("temporary"), step.get("destination"), step)
                for step in record["steps"]
                if isinstance(step, dict)
            ]
            if len(entries) != len(record["steps"]):
                raise ValueError(_tr("The record of the interrupted restore is not valid."))
        else:
            entries = [(names[0], names[1], {}) for names in record.get("staged", [])]
        for temporary_name, destination_name, step in entries:
            temporary = self._inside(route_root, str(temporary_name))
            destination = self._inside(route_root, str(destination_name))
            if temporary is None or destination is None:
                raise ValueError(_tr("The record of the interrupted restore is not valid."))
            steps.append((temporary, destination, step))
        return steps

    @staticmethod
    def _marker_rolled_back(record: dict) -> bool:
        return record.get("state") == "rolled_back"

    def _finish_interrupted_restore(self, marker: Path, route_root: Path) -> bool:
        """Finishes a restore an MO2 that died left halfway, as it would have
        gone on, in route_root (the route the restore window shows: the
        instance folder may have moved since the marker was written). A step
        counts as done only when its destination holds the file the marker
        recorded; a step still to do needs its copy as recorded and, in its
        destination, the original the restore found. Anything else (a save
        the game wrote since, a rollback, a newer restore) leaves everything
        as it is, and nothing is removed. Returns whether it was finished;
        when not, the originals stay in the marker's folder."""
        replaced = marker.parent
        record = json.loads(marker.read_text(encoding="utf-8"))
        if self._marker_rolled_back(record) or record.get("version") != self.RestoreMarkerVersion:
            # a rolled-back restore is never finished, and a marker without
            # recorded contents can't be confirmed
            return False
        pending: list[tuple[Path, Path]] = []
        leftover_copies: list[Path] = []
        for temporary, destination, step in self._marker_steps(record, route_root):
            if self._matches_fingerprint(destination, step):
                # in place; a copy still beside it only repeats it
                if temporary.is_file() and self._matches_fingerprint(temporary, step):
                    leftover_copies.append(temporary)
                elif os.path.lexists(temporary):
                    return False
                continue
            if not self._matches_fingerprint(temporary, step):
                # neither placed nor still waiting as recorded
                return False
            if os.path.lexists(destination):
                # still the original the restore found, or the game wrote it
                # since: then it is newer progress, and nothing is finished
                original = self._inside(replaced, destination.relative_to(route_root).as_posix())
                if original is None or not original.is_file() or not self._contents_match(destination, original):
                    return False
            pending.append((temporary, destination))
        removals: list[Path] = []
        for original_name, kept_name in record.get("remove", []):
            original = self._inside(route_root, str(original_name))
            kept = self._inside(replaced, str(kept_name))
            if original is None or kept is None:
                raise ValueError(_tr("The record of the interrupted restore is not valid."))
            if not os.path.lexists(original):
                continue
            if not kept.is_file() or not self._contents_match(original, kept):
                return False
            removals.append(original)
        # every step is confirmed: only now does anything change
        for temporary, destination in pending:
            os.replace(temporary, destination)
        for temporary in leftover_copies:
            temporary.unlink(missing_ok=True)
        for original in removals:
            original.unlink()
        marker.unlink()
        return True

    def _leave_interrupted_restore(self, marker: Path, route_root: Path) -> None:
        """Drops the copies an unfinished restore left beside the route's
        files (the backup still has them) and its marker; the route stays as
        it is, and the originals stay in the marker's folder."""
        record = json.loads(marker.read_text(encoding="utf-8"))
        for temporary, _destination, _step in self._marker_steps(record, route_root):
            if temporary.name.endswith(".restoring"):
                temporary.unlink(missing_ok=True)
        marker.unlink()

    def _retire_rolled_back_marker(self, marker: Path) -> None:
        """A rolled-back restore whose folder the user has opened: its marker
        is renamed, so it is neither offered again nor blocks new restores;
        the record and the originals stay in the folder."""
        retired = marker.with_name(".restore-rolled-back.json")
        os.replace(marker, retired)

    def _sweep_stray_restore_copies(self, route_root: Path, referenced: set[str]) -> None:
        """Copies a restore left beside the route's files when MO2 died before
        any took its place (no marker names them): the backup still has them."""
        prefix = "." + _game()["stem"].casefold() + "."
        now = datetime.now().timestamp()
        try:
            folders = [route_root] + [entry for entry in route_root.iterdir() if entry.is_dir()]
        except OSError:
            return
        for folder in folders:
            try:
                files = [entry for entry in folder.iterdir() if entry.is_file()]
            except OSError:
                continue
            for file in files:
                name = file.name.casefold()
                if not (name.startswith(prefix) and name.endswith(".restoring")):
                    continue
                if os.path.normcase(str(file)) in referenced:
                    continue
                try:
                    info = file.stat()
                    # made when the copy was (the copy keeps the backup's
                    # modification time): a restore running in another MO2
                    # window right now keeps its copies
                    created = getattr(info, "st_birthtime", info.st_ctime)
                    if now - created < 600:
                        continue
                    file.unlink()
                    qInfo(f"Elden Ring MO2 Save Isolation: removed the leftover restore copy '{file}'.")
                except OSError as error:
                    qInfo(f"Elden Ring MO2 Save Isolation: could not remove '{file}': {error}")

    def _marker_route(self, record: dict, candidates: list[Path]) -> Path:
        """The route a marker belongs to, among the routes the restore window
        shows that share its "replaced" folder (a route and its Reforged
        online saves inside it): the one at the recorded path, else (the
        instance folder moved) the one of the same kind."""
        recorded = Path(str(record.get("route", "")))
        recorded_key = self._normalized_path(recorded)
        for candidate in candidates:
            if self._normalized_path(candidate) == recorded_key:
                return candidate
        online = recorded.name.casefold() == self._ReforgedOnlineSavesFolder.casefold()
        for candidate in candidates:
            if (candidate.name.casefold() == self._ReforgedOnlineSavesFolder.casefold()) == online:
                return candidate
        return candidates[0]

    def _collect_restore_markers(
        self, routes: list[tuple[Path, Path]]
    ) -> list[tuple[Path, list[Path]]]:
        """(marker, the routes sharing its "replaced" folder), each marker once:
        a route and its Reforged online entry share that folder."""
        found: dict[str, tuple[Path, list[Path]]] = {}
        for route_root, replaced_root in routes:
            for marker in self._interrupted_restores(replaced_root):
                key = os.path.normcase(os.path.normpath(os.path.abspath(str(marker))))
                entry = found.setdefault(key, (marker, []))
                entry[1].append(route_root)
        return list(found.values())

    def _offer_to_finish_restores(self, parent, routes: list[tuple[Path, Path]]) -> None:
        """A restore that MO2 didn't finish (it closed or crashed while the
        files took their places) is found here and finished on request. One a
        failed rollback left only points to the folder with the originals.
        routes: (route folder, its backups' "replaced" folder)."""
        markers: list[tuple[Path, Path, dict]] = []  # (marker, route, record)
        referenced: set[str] = set()
        for marker, candidates in self._collect_restore_markers(routes):
            try:
                record = json.loads(marker.read_text(encoding="utf-8"))
                if not isinstance(record, dict):
                    raise ValueError("not a record")
                route_root = self._marker_route(record, candidates)
                markers.append((marker, route_root, record))
                for temporary, _destination, _step in self._marker_steps(record, route_root):
                    referenced.add(os.path.normcase(str(temporary)))
            except (OSError, UnicodeError, ValueError, KeyError, TypeError, AttributeError, IndexError) as error:
                # its copies are left alone
                referenced.add("*")
                qInfo(f"Elden Ring MO2 Save Isolation: could not read the restore marker '{marker}': {error}")
        if "*" not in referenced:
            for route_root, _replaced_root in routes:
                self._sweep_stray_restore_copies(route_root, referenced)
        for marker, route_root, record in markers:
            route = str(route_root)
            if self._marker_rolled_back(record):
                # given up: never finished, only the kept originals are shown
                if self._ask_confirmation(
                    parent,
                    _tr("Restore rolled back in part"),
                    _tr("A restore into this route failed, and MO2 could not put every "
                        "file back as it was, so the route may hold some restored files "
                        "and some old ones. Check its saves before playing.\n\n"
                        "Route:\n{route}\n\nThe saves the restore was replacing are kept "
                        "in:\n{path}").format(route=route, path=marker.parent),
                    _tr("Open the folder"),
                    _tr("Not now"),
                    "warning",
                ):
                    QDesktopServices.openUrl(QUrl.fromLocalFile(str(marker.parent)))
                    try:
                        self._retire_rolled_back_marker(marker)
                    except OSError as error:
                        qInfo(
                            "Elden Ring MO2 Save Isolation: could not retire the restore "
                            f"marker '{marker}': {error}"
                        )
                continue
            if not self._ask_confirmation(
                parent,
                _tr("Finish the interrupted restore?"),
                _tr("MO2 closed while it was restoring a backup into this route, so the "
                    "route may hold some restored files and some old ones. MO2 finishes "
                    "it only if every file is still as the restore left it.\n\n"
                    "Route:\n{route}\n\nThe saves it was replacing are kept in:\n{path}").format(
                    route=route, path=marker.parent
                ),
                _tr("Finish the restore"),
                _tr("Not now"),
                "warning",
            ):
                continue
            busy_reason = self._transfer_blocked_reason()
            if busy_reason:
                self._show_notice(parent, _tr("Restore not finished"), busy_reason, "warning")
                return
            try:
                finished = self._finish_interrupted_restore(marker, route_root)
                if not finished:
                    self._leave_interrupted_restore(marker, route_root)
            except (OSError, UnicodeError, ValueError, KeyError, TypeError, AttributeError, IndexError) as error:
                self._show_notice(
                    parent,
                    _tr("Restore not finished"),
                    _tr("The interrupted restore could not be finished. The saves it was "
                        "replacing are kept in:\n{path}\n\n{error}").format(path=marker.parent, error=error),
                    "warning",
                )
                continue
            self._refresh_save_checks()
            if finished:
                qInfo(f"Elden Ring MO2 Save Isolation: finished the interrupted restore into '{route}'.")
                self._show_notice(
                    parent,
                    _tr("Backup restored"),
                    _tr("The interrupted restore is finished. The saves it replaced are in:\n{path}").format(
                        path=marker.parent
                    ),
                    "success",
                )
            else:
                qInfo(
                    f"Elden Ring MO2 Save Isolation: left the interrupted restore into '{route}' "
                    "as it was: its files could not be confirmed as the restore left them."
                )
                self._show_notice(
                    parent,
                    _tr("Restore not finished"),
                    _tr("MO2 could not confirm that the route's saves are still as the "
                        "restore left them, so it left them as they are; nothing was "
                        "deleted. The saves the restore was replacing are kept in:\n{path}").format(
                        path=marker.parent
                    ),
                    "warning",
                )

    def _display_restore_dialog(
        self, profile_directory: Path, parent=None, route: Path | None = None, backup: Path | None = None
    ) -> None:
        base = self._instance_base()
        if base is None:
            return
        dialog = QDialog(parent or self.__parent_widget)
        dialog.setObjectName("EldenRingSaveRestoreDialog")
        dialog.setWindowTitle(_tr("Restore an Elden Ring save backup"))
        dialog.setMinimumSize(720, 460)
        dialog.resize(820, 520)
        layout = QVBoxLayout(dialog)
        layout.setContentsMargins(16, 16, 16, 12)
        layout.setSpacing(12)

        intro = QLabel(
            _tr("Before each launch MO2 copies the saves of the route the game "
            "will use, when they changed since the last copy. Choose a route and "
            "a copy to bring back; the saves it replaces are kept in the "
            "backups' \"replaced\" folder."),
            dialog,
        )
        intro.setWordWrap(True)
        layout.addWidget(intro)

        routes, current_route = self._save_transfer_routes(profile_directory)
        route_row = QHBoxLayout()
        route_row.addWidget(QLabel(_tr("Save route:"), dialog))
        route_combo = QComboBox(dialog)
        for label, route_id, route_path in routes:
            is_global = route_id == self.GlobalShared
            route_combo.addItem(
                label,
                (route_id, str(route_path), str(self._auto_backup_root(route_path, base, is_global))),
            )
            if route_id == current_route:
                route_combo.setCurrentIndex(route_combo.count() - 1)
            # Reforged's online play keeps its own save inside the route, and
            # the game plugin backs it up apart, to "<route> Backups/online"
            online_backups = route_path.parent / f"{route_path.name} Backups" / "online"
            if not is_global and online_backups.is_dir():
                route_combo.addItem(
                    _tr("{label} — ELDEN RING Reforged (online)").format(label=label),
                    (
                        f"{route_id}:online",
                        str(route_path / self._ReforgedOnlineSavesFolder),
                        str(online_backups),
                    ),
                )
        # the route this profile uses or the one asked for, not always the standard one
        if route is None:
            route = self._active_save_directory_directory(
                profile_directory, self._effective_mode_directory(profile_directory)
            )
        for index in range(route_combo.count()):
            if route is not None and self._normalized_path(
                Path(route_combo.itemData(index)[1])
            ) == self._normalized_path(route):
                route_combo.setCurrentIndex(index)
                break
        wanted_backup = [str(backup)] if backup is not None else []
        route_row.addWidget(route_combo, 1)
        layout.addLayout(route_row)

        backup_list = QListWidget(dialog)
        backup_list.setObjectName("saveRestoreBackupList")
        layout.addWidget(backup_list, 1)
        status = QLabel(dialog)
        status.setWordWrap(True)
        layout.addWidget(status)

        buttons = QHBoxLayout()
        open_button = QPushButton(_tr("Open backups folder"), dialog)
        restore_button = QPushButton(_tr("Restore selected backup"), dialog)
        close_button = QPushButton(_tr("Close"), dialog)
        buttons.addWidget(open_button)
        buttons.addStretch(1)
        buttons.addWidget(restore_button)
        buttons.addWidget(close_button)
        layout.addLayout(buttons)

        def selected_route() -> tuple[str, Path, Path]:
            route_id, route_path, backup_root = route_combo.currentData()
            return route_id, Path(route_path), Path(backup_root)

        def refresh() -> None:
            backup_list.clear()
            _route_id, _route_root, root = selected_route()
            backups = []
            try:
                if root.is_dir():
                    backups = sorted(
                        (entry for entry in root.iterdir() if entry.is_dir() and not entry.name.startswith(".")),
                        key=self._backup_age_key,
                        reverse=True,
                    )
            except OSError as error:
                # this runs from a Qt signal: the list stays empty instead
                qInfo(f"Elden Ring MO2 Save Isolation: could not list '{root}': {error}")
            for backup in backups:
                try:
                    label = self._backup_label(backup)
                except OSError:
                    continue
                item = QListWidgetItem(label, backup_list)
                item.setData(Qt.ItemDataRole.UserRole, str(backup))
                item.setToolTip(str(backup))
            if backups:
                backup_list.setCurrentRow(0)
                for row in range(backup_list.count()):
                    if wanted_backup and backup_list.item(row).data(Qt.ItemDataRole.UserRole) == wanted_backup[0]:
                        backup_list.setCurrentRow(row)
                wanted_backup.clear()
                status.setText(_tr("{count} backup(s), newest first.").format(count=len(backups)))
            else:
                status.setText(_tr("No automatic backups of this route yet. MO2 makes one "
                                   "before the next launch that uses it."))
            restore_button.setEnabled(bool(backups))
            open_button.setEnabled(root.is_dir())

        def restore() -> None:
            item = backup_list.currentItem()
            if item is None:
                return
            busy_reason = self._transfer_blocked_reason()
            if busy_reason:
                self._show_notice(dialog, _tr("Backup not restored"), busy_reason, "warning")
                return
            route_id, route_root, root = selected_route()
            backup = Path(item.data(Qt.ItemDataRole.UserRole))
            # an earlier restore into this route that is not settled: a new
            # one would put its files over the ones that restore recorded
            unsettled = self._interrupted_restores(root.parent / "replaced")
            if unsettled:
                self._show_notice(
                    dialog,
                    _tr("Backup not restored"),
                    _tr("An earlier restore into this route is not settled yet, so MO2 "
                        "does not start another one. Reopen this window to deal with it "
                        "first. The saves it was replacing are kept in:\n{path}").format(
                        path=unsettled[0].parent
                    ),
                    "warning",
                )
                return
            if not self._ask_confirmation(
                dialog,
                _tr("Restore this backup?"),
                _tr("{backup}\n\nThe current saves of this route are moved to the "
                "backups' \"replaced\" folder first, so nothing is lost.\n\n"
                "Route:\n{route}").format(backup=item.text(), route=route_root),
                _tr("Restore"),
                _tr("Cancel"),
                "warning",
                default_accept=False,
            ):
                return
            # the game may have been started while the question was open
            busy_reason = self._transfer_blocked_reason()
            if busy_reason:
                self._show_notice(dialog, _tr("Backup not restored"), busy_reason, "warning")
                return
            try:
                replaced = self._restore_backup(backup, route_root, root.parent / "replaced")
                self._refresh_save_checks()
            except OSError as error:
                self._show_notice(
                    dialog,
                    _tr("Backup not restored"),
                    _tr("The backup could not be restored.\n\n{error}").format(error=error),
                    "warning",
                )
                return
            qInfo(
                f"Elden Ring MO2 Save Isolation: restored backup '{backup}' into '{route_root}'."
            )
            note = (
                _tr("\n\nThe saves it replaced are in:\n{path}").format(path=replaced)
                if replaced is not None
                else ""
            )
            self._show_notice(
                dialog,
                _tr("Backup restored"),
                _tr("The save route now holds the selected backup.") + note,
                "success",
            )
            refresh()

        route_combo.currentIndexChanged.connect(lambda _index: refresh())
        restore_button.clicked.connect(restore)
        open_button.clicked.connect(
            lambda: QDesktopServices.openUrl(QUrl.fromLocalFile(str(selected_route()[2])))
        )
        close_button.clicked.connect(dialog.accept)
        refresh()

        def finish_interrupted_restores() -> None:
            # a timer callback: nothing may escape into Qt
            try:
                restore_routes = []
                for index in range(route_combo.count()):
                    _route_id, route_path, backup_root = route_combo.itemData(index)
                    restore_routes.append((Path(route_path), Path(backup_root).parent / "replaced"))
                self._offer_to_finish_restores(dialog, restore_routes)
                refresh()
            except Exception as error:
                qInfo(f"Elden Ring MO2 Save Isolation: could not check for interrupted restores: {error!r}")

        # once the window shows: a restore MO2 didn't finish is offered first
        QTimer.singleShot(0, finish_interrupted_restores)
        dialog.exec()

    def _display_transfer_dialog(
        self, profile_directory: Path, profile_name: str, parent=None
    ) -> None:
        dialog = QDialog(parent or self.__parent_widget)
        dialog.setObjectName("EldenRingSaveTransferDialog")
        dialog.setWindowTitle(_tr("Elden Ring save transfer"))
        dialog.setMinimumSize(780, 520)
        dialog.resize(900, 600)
        dialog.setSizeGripEnabled(True)

        layout = QVBoxLayout(dialog)
        layout.setContentsMargins(16, 16, 16, 12)
        layout.setSpacing(12)

        header = QFrame(dialog)
        header.setObjectName("saveTransferHeader")
        header_layout = QVBoxLayout(header)
        header_layout.setContentsMargins(13, 10, 13, 10)
        header_layout.setSpacing(3)
        _add_circular_heading(
            header_layout,
            header,
            _tr("Transfer an Elden Ring save"),
            "saveTransferTitle",
            ":/MO/gui/mainwindow/files/save.svg",
            "saveTransferHeaderIcon",
            30,
            "S",
        )
        intro = QLabel(
            _trs("Copy one save between storage routes: a vanilla .sl2 or a Seamless "
            "Co-op .co2. The selected MO2 profile is {profile}. Its account folder is "
            "preserved, and the copy is named ER0000 at the destination with the "
            "same extension.").format(profile=profile_name),
            header,
        )
        intro.setObjectName("saveTransferSubtitle")
        intro.setWordWrap(True)
        header_layout.addWidget(intro)
        layout.addWidget(header)

        routes, current_profile_route = self._save_transfer_routes(profile_directory)
        route_paths = {route_id: path for _label, route_id, path in routes}

        route_card = QFrame(dialog)
        route_card.setObjectName("saveTransferRouteCard")
        route_card.setFrameShape(QFrame.Shape.StyledPanel)
        route_layout = QVBoxLayout(route_card)
        route_layout.setContentsMargins(12, 9, 12, 10)
        route_layout.setSpacing(7)
        route_heading = QLabel(_tr("Save routes"), route_card)
        route_heading.setObjectName("saveTransferSectionHeading")
        route_layout.addWidget(route_heading)

        source_row = QHBoxLayout()
        source_row.setSpacing(10)
        source_row.addWidget(QLabel(_tr("Copy from:"), route_card))
        source_combo = QComboBox(route_card)
        source_combo.setObjectName("saveTransferSourceRoute")
        for label, route_id, _path in routes:
            source_combo.addItem(label, route_id)
        source_row.addWidget(source_combo, 1)
        route_layout.addLayout(source_row)

        destination_row = QHBoxLayout()
        destination_row.setSpacing(10)
        destination_row.addWidget(QLabel(_tr("Copy to:"), route_card))
        destination_combo = QComboBox(route_card)
        destination_combo.setObjectName("saveTransferDestinationRoute")
        destination_combo.addItem(_tr("Choose a destination…"), "")
        for label, route_id, _path in routes:
            destination_combo.addItem(label, route_id)
        destination_row.addWidget(destination_combo, 1)
        route_layout.addLayout(destination_row)
        layout.addWidget(route_card)

        path_card = QFrame(dialog)
        path_card.setObjectName("saveTransferPathCard")
        path_card.setFrameShape(QFrame.Shape.StyledPanel)
        path_layout = QVBoxLayout(path_card)
        path_layout.setContentsMargins(12, 8, 12, 8)
        path_layout.setSpacing(4)
        source_folder_label = QLabel(path_card)
        source_folder_label.setObjectName("saveTransferSourcePath")
        source_folder_label.setWordWrap(True)
        source_folder_label.setTextInteractionFlags(
            Qt.TextInteractionFlag.TextSelectableByMouse
        )
        path_layout.addWidget(source_folder_label)
        destination_folder_label = QLabel(
            _tr("Destination folder: choose a route above."), path_card
        )
        destination_folder_label.setObjectName("saveTransferDestinationPath")
        destination_folder_label.setWordWrap(True)
        destination_folder_label.setTextInteractionFlags(
            Qt.TextInteractionFlag.TextSelectableByMouse
        )
        path_layout.addWidget(destination_folder_label)
        layout.addWidget(path_card)

        list_heading = QLabel(_tr("Save files in the selected source"), dialog)
        list_heading.setObjectName("saveTransferListHeading")
        layout.addWidget(list_heading)

        save_list = QListWidget(dialog)
        save_list.setObjectName("saveTransferList")
        save_list.setSelectionMode(QListWidget.SelectionMode.SingleSelection)
        save_list.setMinimumHeight(150)
        layout.addWidget(save_list, 1)

        status_card = QFrame(dialog)
        status_card.setObjectName("saveTransferStatusCard")
        status_card.setFrameShape(QFrame.Shape.StyledPanel)
        status_layout = QVBoxLayout(status_card)
        status_layout.setContentsMargins(12, 7, 12, 7)
        status_label = QLabel(status_card)
        status_label.setObjectName("saveTransferStatus")
        status_label.setWordWrap(True)
        status_layout.addWidget(status_label)
        layout.addWidget(status_card)

        button_row = QHBoxLayout()
        button_row.addStretch(1)
        copy_button = QPushButton(_tr("Copy selected save"))
        copy_button.setObjectName("saveTransferCopyButton")
        close_button = QPushButton(_tr("Close"))
        close_button.setObjectName("saveTransferCloseButton")
        button_row.addWidget(copy_button)
        button_row.addWidget(close_button)
        layout.addLayout(button_row)

        active_mode = self._effective_mode_directory(profile_directory)
        active_path = self._active_save_directory_directory(profile_directory, active_mode)
        source_index = 0
        for index in range(source_combo.count()):
            route_path = route_paths.get(source_combo.itemData(index))
            if route_path is not None and self._normalized_path(route_path) == self._normalized_path(active_path):
                source_index = index
                break
        source_combo.setCurrentIndex(source_index)

        def transfer_is_available() -> bool:
            source_root = route_paths.get(source_combo.currentData())
            destination_root = route_paths.get(destination_combo.currentData())
            if (
                save_list.currentItem() is None
                or source_root is None
                or destination_root is None
            ):
                return False
            try:
                return source_root.resolve() != destination_root.resolve()
            except OSError:
                return os.path.normcase(os.path.abspath(str(source_root))) != os.path.normcase(
                    os.path.abspath(str(destination_root))
                )

        def refresh_transfer_choices(*_args) -> None:
            source_id = source_combo.currentData()
            destination_id = destination_combo.currentData()
            source_root = route_paths.get(source_id, Path())
            destination_root = route_paths.get(destination_id)
            source_folder_label.setText(_tr("Source folder: {path}").format(path=source_root))
            destination_folder_label.setText(
                _tr("Destination folder: {path}").format(path=destination_root)
                if destination_root is not None
                else _tr("Destination folder: choose a route above.")
            )

            save_list.clear()
            files = self._list_transferable_saves(source_root, self._known_save_suffixes())
            for save_path in files:
                try:
                    relative_path = save_path.relative_to(source_root)
                    display_path = relative_path.as_posix()
                except ValueError:
                    display_path = save_path.name
                item = QListWidgetItem(display_path)
                item.setData(Qt.ItemDataRole.UserRole, str(save_path))
                save_list.addItem(item)

            same_route = False
            if destination_root is not None:
                try:
                    same_route = source_root.resolve() == destination_root.resolve()
                except OSError:
                    same_route = os.path.normcase(os.path.abspath(str(source_root))) == os.path.normcase(
                        os.path.abspath(str(destination_root))
                    )

            if same_route:
                status_label.setText(
                    _tr("Source and destination are the same folder. Nothing will be copied.")
                )
            elif not files:
                status_label.setText(_tr("No save files were found in this source folder."))
            else:
                status_label.setText(
                    _tr("{count} save file(s) found. Select exactly one file to copy.").format(count=len(files))
                )
            copy_button.setEnabled(transfer_is_available())

        def copy_selected_save() -> None:
            item = save_list.currentItem()
            source_id = source_combo.currentData()
            destination_id = destination_combo.currentData()
            source_root = route_paths.get(source_id)
            destination_root = route_paths.get(destination_id)
            if item is None or source_root is None or destination_root is None:
                return

            source_path = Path(item.data(Qt.ItemDataRole.UserRole))
            if source_path.suffix.casefold() not in self._known_save_suffixes() or self._is_reparse_point(
                source_path
            ):
                self._show_notice(
                    dialog,
                    _tr("Invalid save file"),
                    _tr("Choose a regular save file."),
                    "warning",
                )
                return
            try:
                source_root_resolved = source_root.resolve()
                source_path_resolved = source_path.resolve(strict=True)
                relative_path = source_path_resolved.relative_to(source_root_resolved)
                destination_root_resolved = destination_root.resolve()
            except (OSError, ValueError) as error:
                self._show_notice(
                    dialog,
                    _tr("Save path could not be resolved"),
                    _tr("The selected save is no longer inside its source folder. Nothing was copied.\n\n{error}").format(error=error),
                    "warning",
                )
                return

            # a running game, or Steam saves still hidden by an unfinished
            # launch, would undo or misplace the copy
            busy_reason = self._transfer_blocked_reason()
            if busy_reason:
                self._show_notice(dialog, _tr("Save not copied"), busy_reason, "warning")
                return

            destination_relative_path = (
                relative_path.parent / f"{_game()['stem']}{source_path_resolved.suffix.lower()}"
            )
            destination_path = destination_root_resolved / destination_relative_path
            if source_path_resolved == destination_path.resolve():
                self._show_notice(
                    dialog,
                    _tr("Same save file"),
                    _tr("Source and destination point to the same file. Nothing was copied."),
                    "info",
                )
                return
            if destination_path.exists():
                if not destination_path.is_file() or self._is_reparse_point(destination_path):
                    self._show_notice(
                        dialog,
                        _tr("Destination is not a save file"),
                        _tr("The destination cannot be replaced safely:\n\n{path}").format(path=destination_path),
                        "warning",
                    )
                    return
                try:
                    if self._same_file_contents(source_path_resolved, destination_path):
                        self._show_notice(
                            dialog,
                            _tr("Save already matches"),
                            _tr("The destination already contains an identical save. No second copy was made."),
                            "info",
                        )
                        return
                except OSError as error:
                    self._show_notice(
                        dialog, _tr("Could not compare saves"), str(error), "warning"
                    )
                    return
                prompt = (
                    _tr("The destination already has a different save. Replace that file?")
                )
            else:
                prompt = (
                    _tr("Copy this one save file to the selected route? Any missing ID folder will be created.")
                )
            accepted = self._ask_confirmation(
                dialog,
                _tr("Copy one save file"),
                _tr("{prompt}\n\nFrom:\n{source}\n\n"
                "To:\n{destination}\n\n"
                "Close Elden Ring before copying. This operation copies only "
                "the selected save and its .bak, if it has one.").format(
                    prompt=prompt, source=source_path_resolved, destination=destination_path
                ),
                _tr("Replace save") if destination_path.exists() else _tr("Copy save"),
                _tr("Cancel"),
                "warning",
                default_accept=False,
            )
            if not accepted:
                return
            # the game may have been started while the question was open
            busy_reason = self._transfer_blocked_reason()
            if busy_reason:
                self._show_notice(dialog, _tr("Save not copied"), busy_reason, "warning")
                return

            temporary_path = None
            backup_path = None
            bak_backup = None
            destination_bak = destination_path.with_name(destination_path.name + ".bak")
            source_bak = source_path_resolved.with_name(source_path_resolved.name + ".bak")
            try:
                bak_is_plain = not os.path.lexists(destination_bak) or (
                    destination_bak.is_file() and not self._is_reparse_point(destination_bak)
                )
            except OSError:
                bak_is_plain = False
            # replaced saves of the Steam route are kept inside the instance,
            # never beside the Steam folder
            instance_base = self._instance_base()
            if instance_base is not None and self._normalized_path(
                destination_root_resolved
            ) == self._normalized_path(self._global_save_directory()):
                transfer_backup_root = instance_base / _game()["global_backups"]
            else:
                transfer_backup_root = destination_root_resolved.parent / (
                    destination_root_resolved.name + " Backups"
                )
            try:
                destination_path.parent.mkdir(parents=True, exist_ok=True)
                if destination_path.exists():
                    backup_root = transfer_backup_root
                    backup_path = backup_root / destination_relative_path
                    backup_path.parent.mkdir(parents=True, exist_ok=True)
                    timestamp = datetime.now().strftime("%Y%m%d-%H%M%S-%f")
                    original_backup_path = backup_path.with_name(
                        f"{backup_path.stem}.{timestamp}{backup_path.suffix}"
                    )
                    backup_path = original_backup_path
                    suffix = 2
                    while os.path.lexists(backup_path):
                        backup_path = original_backup_path.with_name(
                            f"{original_backup_path.stem}-{suffix}"
                            f"{original_backup_path.suffix}"
                        )
                        suffix += 1
                    shutil.move(str(destination_path), str(backup_path))
                # the old .bak belongs to the character being replaced: it
                # leaves before the new save arrives, never beside it
                if bak_is_plain and destination_bak.is_file():
                    bak_backup = (
                        backup_path.with_name(backup_path.name + ".bak")
                        if backup_path is not None
                        else transfer_backup_root
                        / destination_relative_path.parent
                        / f"{_game()['stem']}.{datetime.now().strftime('%Y%m%d-%H%M%S-%f')}{destination_path.suffix}.bak"
                    )
                    bak_backup.parent.mkdir(parents=True, exist_ok=True)
                    shutil.move(str(destination_bak), str(bak_backup))
                with tempfile.NamedTemporaryFile(
                    prefix=f".{destination_path.name}.",
                    suffix=".copying",
                    dir=destination_path.parent,
                    delete=False,
                ) as temporary_file:
                    temporary_path = Path(temporary_file.name)
                shutil.copy2(source_path_resolved, temporary_path)
                os.replace(temporary_path, destination_path)
                temporary_path = None
            except OSError as error:
                recovery_note = ""
                if (
                    backup_path is not None
                    and backup_path.exists()
                    and not destination_path.exists()
                ):
                    try:
                        destination_path.parent.mkdir(parents=True, exist_ok=True)
                        # the backups of the Steam route are in the instance,
                        # often on another drive: os.replace can't cross it
                        shutil.move(str(backup_path), str(destination_path))
                        backup_path = None
                    except OSError as restore_error:
                        recovery_note = (
                            _tr("\n\nThe previous destination is preserved at:\n"
                            "{path}\n\nRestore error: {error}").format(path=backup_path, error=restore_error)
                        )
                if (
                    bak_backup is not None
                    and bak_backup.exists()
                    and not os.path.lexists(destination_bak)
                ):
                    try:
                        shutil.move(str(bak_backup), str(destination_bak))
                    except OSError as restore_error:
                        recovery_note += (
                            _tr("\n\nThe previous destination is preserved at:\n"
                            "{path}\n\nRestore error: {error}").format(path=bak_backup, error=restore_error)
                        )
                self._show_notice(
                    dialog,
                    _tr("Save copy failed"),
                    _tr("The selected file could not be copied.\n\n{error}").format(error=error)
                    + recovery_note,
                    "warning",
                )
                return
            finally:
                if temporary_path is not None:
                    try:
                        temporary_path.unlink(missing_ok=True)
                    except OSError:
                        pass

            # the source's .bak comes along
            bak_note = ""
            try:
                if (
                    bak_is_plain
                    and source_bak.is_file()
                    and not self._is_reparse_point(source_bak)
                ):
                    shutil.copy2(source_bak, destination_bak)
            except OSError as error:
                bak_note = _tr("\n\nThe save was copied, but its .bak could not be "
                               "updated: {error}").format(error=error)

            backup_note = (
                _tr("\n\nThe previous destination was moved to:\n{path}").format(path=backup_path)
                if backup_path is not None
                else ""
            )
            self._show_notice(
                dialog,
                _tr("Save copied"),
                _tr("Copied and prepared the game save:\n{path}").format(path=destination_path)
                + backup_note
                + bak_note,
                "success",
            )
            self._refresh_save_checks()
            refresh_transfer_choices()

        source_combo.currentIndexChanged.connect(refresh_transfer_choices)
        destination_combo.currentIndexChanged.connect(refresh_transfer_choices)
        save_list.currentRowChanged.connect(
            lambda _row: copy_button.setEnabled(transfer_is_available())
        )
        copy_button.clicked.connect(copy_selected_save)
        close_button.clicked.connect(dialog.accept)
        refresh_transfer_choices()
        dialog.exec()

    def _set_native_save_group_plugin_owned(
        self, dialog, plugin_controls_active: bool
    ) -> None:
        # The native group is part of MO2's new-instance wizard. Profiles no
        # longer has a save-mode panel; all post-creation routing lives in Tools.
        native_save_group = dialog.findChild(QGroupBox, "eldenRingSaveIsolationGroup")
        if native_save_group is not None:
            native_save_group.setProperty(
                "_eldenRingSaveUiPluginControlsActive",
                bool(plugin_controls_active),
            )
            native_save_group.setVisible(not plugin_controls_active)

    def _restore_native_dialog(self, dialog) -> None:
        self._set_native_save_group_plugin_owned(dialog, False)

        native_transfer = dialog.findChild(QPushButton, "transferButton")
        if native_transfer is not None:
            original_visible = native_transfer.property(
                "_eldenRingOriginalTransferVisible"
            )
            original_enabled = native_transfer.property(
                "_eldenRingOriginalTransferEnabled"
            )
            if original_enabled is not None:
                native_transfer.setEnabled(bool(original_enabled))
            if original_visible is not None:
                native_transfer.setVisible(bool(original_visible))
            native_transfer.setProperty("_eldenRingOriginalTransferVisible", None)
            native_transfer.setProperty("_eldenRingOriginalTransferEnabled", None)
        for object_name in (
            "localSavesBox",
            "localIniFilesBox",
            "invalidationBox",
            "profileSavesCheckbox",
            "profileInisCheckbox",
            "archiveInvalidationCheckbox",
        ):
            checkbox = dialog.findChild(QCheckBox, object_name)
            if checkbox is None:
                continue
            original_checked = checkbox.property(
                "_eldenRingSaveUiOriginalChecked"
            )
            if original_checked is not None:
                checkbox.setChecked(bool(original_checked))
                checkbox.setProperty("_eldenRingSaveUiOriginalChecked", None)
            if checkbox.property("_eldenRingSaveUiHidden"):
                checkbox.setProperty("_eldenRingSaveUiHidden", False)
                checkbox.show()

        # another game was picked after this card was added
        card = dialog.findChild(QWidget, self.CreateInstanceCardName)
        if card is not None:
            card.hide()
        dialog.setProperty("_eldenRingSaveUiInjected", False)

    def _is_elden_ring_create_dialog(self, dialog) -> bool:
        if dialog.findChild(QWidget, "games") is not None:
            return self._create_dialog_game_key(dialog) is not None

        # Older MO2 variants may not expose the game picker widget.
        return self._active_instance_is_elden_ring()

    def _create_dialog_game_key(self, dialog) -> str | None:
        # the game picked in the new-instance wizard: Nightreign's name also
        # contains "elden ring", so it is checked first
        games_container = dialog.findChild(QWidget, "games")
        if games_container is None:
            return None
        for button in games_container.findChildren(QCommandLinkButton):
            if not (button.isCheckable() and button.isChecked()):
                continue
            text = button.text().casefold()
            if _GAMES["nightreign"]["button"] in text:
                return "nightreign"
            if _GAMES["eldenring"]["button"] in text:
                return "eldenring"
        return None

    def _default_save_profile_name(self, dialog) -> str:
        # named after the game the new instance is for
        key = self._create_dialog_game_key(dialog) or EldenRingMo2SaveIsolation._game_key
        # stored as the save profile's name: in the language MO2 shows now.
        # Not through _tr, which follows the wizard's game, not this key.
        if key == "nightreign":
            return QCoreApplication.translate(_TR_CONTEXT, "Nightreign Save")
        return QCoreApplication.translate(_TR_CONTEXT, "Elden Ring Save")

    def _active_instance_is_elden_ring(self) -> bool:
        # Elden Ring or Nightreign; the table follows the managed game
        try:
            game = self.__organizer.managedGame()
            key = game.gameShortName().casefold() if game else ""
        except Exception:
            return False
        if key in _GAMES:
            EldenRingMo2SaveIsolation._game_key = key
            return True
        return False

    def _inject_create_instance_dialog(self, dialog, save_checkbox) -> None:
        target_game = self._create_dialog_game_key(dialog)
        EldenRingMo2SaveIsolation._wizard_text_game = target_game
        if not dialog.property("_eldenRingTextGameHooked"):
            dialog.setProperty("_eldenRingTextGameHooked", True)
            dialog.finished.connect(
                lambda _result: setattr(EldenRingMo2SaveIsolation, "_wizard_text_game", None)
            )
        existing_card = dialog.findChild(QWidget, self.CreateInstanceCardName)
        # made for the other game: its texts, save types and save name are that
        # game's, so it is made again
        if existing_card is not None and existing_card.property("gameKey") != target_game:
            existing_card.setParent(None)
            existing_card.deleteLater()
            existing_card = None
        if existing_card is not None:
            existing_card.show()
            mode = dialog.property("_eldenRingSaveMode")
            if mode not in {self.ProfileIsolated, self.InstanceShared, self.GlobalShared}:
                mode = self.ProfileIsolated
            mode_combo = existing_card.findChild(QComboBox, f"{self.CreateInstanceCardName}_mode")
            if mode_combo is not None:
                self._select_dialog_mode(mode_combo, mode)
            self._sync_native_create_instance_mode(dialog, mode)
            copy_checkbox = existing_card.findChild(
                QCheckBox, self.CreateInstanceSaveCopyCheckboxName
            )
            source_combo = existing_card.findChild(
                QComboBox, self.CreateInstanceSaveSourceComboName
            )
            if copy_checkbox is not None and source_combo is not None:
                source_combo.setEnabled(
                    copy_checkbox.isChecked() and copy_checkbox.isEnabled()
                )
            self._hide_create_instance_options(dialog, save_checkbox, mode)
            self._sync_create_instance_game_save_profile_controls(dialog)
            dialog.setProperty("_eldenRingSaveUiInjected", True)
            return

        container = save_checkbox.parentWidget()
        layout = container.layout() if container is not None else None
        if layout is None:
            return

        # the wizard's own rows (fluentSettingRow, as in createinstancedialogui.cpp):
        # a title and its text on the left, the control on the right
        # a plain widget: a group box keeps room for its frame and title
        card = QWidget(container)
        card.setObjectName(self.CreateInstanceCardName)
        card.setProperty("gameKey", target_game)
        card.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Maximum)
        card_layout = QVBoxLayout(card)
        card_layout.setContentsMargins(0, 0, 0, 0)
        card_layout.setSpacing(0)
        insertion_index = layout.indexOf(save_checkbox)
        if insertion_index < 0:
            layout.addWidget(card)
        else:
            layout.insertWidget(insertion_index, card)

        def wizard_row(title: str, description: QLabel, controls: list, under=None) -> QFrame:
            row = QFrame(card)
            row.setObjectName("fluentSettingRow")
            outer_layout = QVBoxLayout(row)
            outer_layout.setContentsMargins(20, 12, 16, 12)
            outer_layout.setSpacing(0)
            # the controls beside the title and its text; what goes under them
            # takes the row's whole width
            row_layout = QHBoxLayout()
            row_layout.setSpacing(16)
            outer_layout.addLayout(row_layout)
            texts = QVBoxLayout()
            texts.setSpacing(2)
            heading = QLabel(title, row)
            heading.setObjectName("fluentSettingTitle")
            texts.addWidget(heading)
            description.setParent(row)
            description.setObjectName(description.objectName() or "fluentSettingDescription")
            description.setProperty("wizardRowText", True)
            description.setWordWrap(True)
            texts.addWidget(description)
            row_layout.addLayout(texts, 1)
            for control in controls:
                control.setParent(row)
                row_layout.addWidget(control, 0, Qt.AlignmentFlag.AlignVCenter)
            if under is not None:
                outer_layout.addLayout(under)
            card_layout.addWidget(row)
            return row

        # save mode: what it does under its title, where it is kept below
        mode_combo = QComboBox(card)
        mode_combo.setObjectName(f"{self.CreateInstanceCardName}_mode")
        mode_combo.setMaxVisibleItems(8)
        # the column of fields of the other steps (FieldColumnWidth in C++)
        mode_combo.setFixedWidth(460)
        for mode, title in (
            (self.ProfileIsolated, _tr("Separate saves per MO2 profile")),
            (self.InstanceShared, _tr("Share modded saves in this instance")),
            (self.GlobalShared, _tr("Use the global Steam save")),
        ):
            mode_combo.addItem(title, mode)
        detail = QLabel(card)
        detail.setObjectName(f"{self.CreateInstanceCardName}_description")
        status = QLabel(card)
        status.setObjectName(f"{self.CreateInstanceCardName}_status")
        status.setProperty("wizardRowText", True)
        status.setWordWrap(True)
        under_mode = QVBoxLayout()
        under_mode.setContentsMargins(0, 4, 0, 0)
        under_mode.addWidget(status)
        wizard_row(_tr("Save mode"), detail, [mode_combo], under_mode)
        mode_combo.currentIndexChanged.connect(
            lambda index: detail.setText(self.mode_description(mode_combo.itemData(index)))
        )
        detail.setText(self.mode_description(mode_combo.currentData()))

        dialog.setProperty("_eldenRingSaveUiInjected", True)
        dialog.setProperty("_eldenRingSaveMode", self.ProfileIsolated)
        self._hide_create_instance_options(
            dialog, save_checkbox, self.ProfileIsolated
        )
        status.setText(
            _tr("Saved for the new instance's Default profile. Its route applies when "
            "that instance starts.")
        )

        # the save types this instance plays with: the starting saves offered
        # below are the ones of these types
        types_layout = QVBoxLayout()
        types_layout.setContentsMargins(0, 8, 0, 0)
        types_layout.setSpacing(8)
        for suffix, title in (
            (".sl2", _tr("Elden Ring, the game's own saves (.sl2)")),
            (".co2", _tr("Seamless Co-op (.co2)")),
            (".cnv", _tr("Convergence (.cnv)")),
            (".err", "ELDEN RING Reforged (.err)"),
        ):
            if suffix in {".err", ".cnv"} and (target_game or self._game_key) != "eldenring":
                continue
            type_box = QCheckBox(card)
            type_box.setObjectName(
                f"{self.CreateInstanceCardName}_type_{suffix.lstrip('.')}"
            )
            type_box.setProperty("saveSuffix", suffix)
            # the title on the left, the switch on the right, as the rows below
            _make_switch(type_box, title, "")
            type_box.setFixedWidth(40)
            type_box.setChecked(suffix == ".sl2")
            type_box.toggled.connect(
                lambda _checked, target=dialog: self._refresh_create_instance_save_sources(
                    target
                )
            )
            type_row = QHBoxLayout()
            type_row.addWidget(QLabel(title, card), 1)
            type_row.addWidget(type_box, 0, Qt.AlignmentFlag.AlignVCenter)
            types_layout.addLayout(type_row)
        types_note = QLabel(
            _tr("The saves of the types turned on can be copied in as the starting "
            "save. MO2 keeps every type apart in the same way."),
            card,
        )
        types_note.setObjectName(f"{self.CreateInstanceCardName}_typesNote")
        wizard_row(_tr("Save types"), types_note, [], types_layout)

        # a named game save profile: its switch and its name
        game_save_profile_checkbox = QCheckBox(card)
        game_save_profile_checkbox.setObjectName(
            self.CreateInstanceGameSaveProfileCheckboxName
        )
        game_save_profile_checkbox.setToolTip(
            _tr("Create a separate named save choice managed in Tools > "
            "Save isolation.")
        )
        _make_switch(
            game_save_profile_checkbox,
            _tr("Create a named game save profile"),
            game_save_profile_checkbox.toolTip(),
        )
        game_save_profile_name = QLineEdit(card)
        game_save_profile_name.setObjectName(
            self.CreateInstanceGameSaveProfileNameEditName
        )
        game_save_profile_name.setPlaceholderText(_tr("For example: Main playthrough"))
        game_save_profile_name.setMaxLength(64)
        # with the switch beside it, as wide as the save mode list above
        game_save_profile_name.setFixedWidth(460 - 40 - 16)
        game_save_profile_name.setToolTip(
            _trs("This name distinguishes the Elden Ring save profile in MO2. "
            "The game loads the selected file as ER0000.sl2.")
        )
        game_save_profile_name.setEnabled(False)
        game_save_profile_note = QLabel(card)
        game_save_profile_note.setObjectName(
            self.CreateInstanceGameSaveProfileNoteName
        )
        # a switch without text: only the switch, flush with the lists above
        game_save_profile_checkbox.setFixedWidth(40)
        wizard_row(
            _tr("Game save profile"),
            game_save_profile_note,
            [game_save_profile_name, game_save_profile_checkbox],
        )

        # a starting save: its switch, and which one with a refresh beside it
        copy_checkbox = QCheckBox(card)
        copy_checkbox.setObjectName(self.CreateInstanceSaveCopyCheckboxName)
        copy_checkbox.setToolTip(
            _trs("Choose a save from Steam or a detected Elden Ring MO2 profile. "
            "The file is copied as ER0000 with its own extension after the new "
            "instance is opened.")
        )
        _make_switch(
            copy_checkbox,
            _tr("Copy an existing save into the new instance"),
            copy_checkbox.toolTip(),
        )
        copy_checkbox.setFixedWidth(40)
        source_combo = QComboBox(card)
        source_combo.setObjectName(self.CreateInstanceSaveSourceComboName)
        source_combo.setSizeAdjustPolicy(
            QComboBox.SizeAdjustPolicy.AdjustToMinimumContentsLengthWithIcon
        )
        source_combo.setMinimumContentsLength(28)
        source_combo.setMaxVisibleItems(8)
        source_combo.view().setMinimumWidth(max(360, source_combo.width()))
        refresh_button = QPushButton(_tr("Refresh saves"), card)
        refresh_button.setToolTip(
            _tr("Search Steam and detected Elden Ring MO2 profiles again.")
        )
        source_status = QLabel(card)
        source_status.setObjectName(self.CreateInstanceSaveStatusName)
        source_row = QHBoxLayout()
        source_row.setContentsMargins(0, 6, 0, 0)
        source_row.setSpacing(8)
        source_row.addWidget(source_combo, 1)
        source_row.addWidget(refresh_button)
        wizard_row(
            _tr("Optional starting save"),
            source_status,
            [copy_checkbox],
            source_row,
        )

        copy_checkbox.toggled.connect(
            lambda checked, combo=source_combo: combo.setEnabled(
                checked and copy_checkbox.isEnabled()
            )
        )
        copy_checkbox.toggled.connect(
            lambda _checked, target=dialog: self._sync_create_instance_game_save_profile_controls(
                target
            )
        )
        game_save_profile_checkbox.toggled.connect(
            lambda checked, target=dialog: self._on_create_instance_game_save_profile_toggled(
                target, checked
            )
        )
        refresh_button.clicked.connect(
            lambda _checked=False, target=dialog: self._refresh_create_instance_save_sources(
                target
            )
        )
        self._refresh_create_instance_save_sources(dialog)

        def choose_mode(mode: str) -> None:
            previous_mode = dialog.property("_eldenRingSaveMode")
            if mode == self.GlobalShared and previous_mode != self.GlobalShared:
                confirmed = self._ask_confirmation(
                    dialog,
                    _tr("Use the global Steam save?"),
                    _tr("This mode shares the save with Steam and every Elden Ring "
                    "instance using the global path. Modded play can change the "
                    "vanilla character. Continue?"),
                    _tr("Use global save"),
                    _tr("Keep current mode"),
                    default_accept=False,
                )
                if not confirmed:
                    self._select_dialog_mode(mode_combo, previous_mode)
                    return
            self._hide_create_instance_options(dialog, save_checkbox, mode)
            dialog.setProperty("_eldenRingSaveMode", mode)
            self._sync_native_create_instance_mode(dialog, mode)
            self._sync_create_instance_game_save_profile_controls(dialog)

        def mode_changed(index: int) -> None:
            mode = mode_combo.itemData(index)
            if mode:
                choose_mode(mode)

        mode_combo.currentIndexChanged.connect(mode_changed)

        self._select_dialog_mode(mode_combo, self.ProfileIsolated)
        self._sync_native_create_instance_mode(dialog, self.ProfileIsolated)
        self._sync_create_instance_game_save_profile_controls(dialog)
        # MO2 Revamped's wizard keeps one size and scrolls a long step; older wizards need
        # room for the card
        if not dialog.property("mo2RevampedFitsPages"):
            dialog.adjustSize()
            dialog.resize(max(dialog.width(), 540), max(dialog.height(), 480))
        qInfo(
            "Elden Ring MO2 Save Isolation: added save-mode options to the "
            "MO2 2.5.2 instance dialog."
        )

        if not dialog.property("_eldenRingSaveUiAcceptedConnected"):
            dialog.setProperty("_eldenRingSaveUiAcceptedConnected", True)
            dialog.accepted.connect(
                lambda target=dialog: self._queue_created_instance_mode(target)
            )

    def _sync_native_create_instance_mode(self, dialog, mode: str) -> None:
        """Keep the fork's profile settings in step with the visible plugin card."""
        self._set_native_save_group_plugin_owned(dialog, True)

        native_combo = dialog.findChild(QComboBox, "eldenRingSaveMode")
        if native_combo is None:
            return
        index = native_combo.findData(mode)
        if index >= 0 and native_combo.currentIndex() != index:
            native_combo.setCurrentIndex(index)

    def _queue_created_instance_mode(self, dialog) -> None:
        if not self._is_elden_ring_create_dialog(dialog):
            return
        mode = dialog.property("_eldenRingSaveMode")
        if mode not in {self.ProfileIsolated, self.InstanceShared, self.GlobalShared}:
            return

        profiles_edit = dialog.findChild(QLineEdit, "profiles")
        base_edit = dialog.findChild(QLineEdit, "base")
        advanced = dialog.findChild(QCheckBox, "advancedPathOptions")
        if advanced is not None and not advanced.isChecked():
            # the simple page creates <location>/profiles; the advanced
            # fields keep whatever they held and are not used
            base_edit = dialog.findChild(QLineEdit, "location")
            profiles_edit = base_edit
        if profiles_edit is None:
            qInfo(
                "Elden Ring MO2 Save Isolation: could not read the new instance's "
                "profiles path; configure its mode in Tools > Elden Ring "
                "Save isolation."
            )
            return

        base_text = base_edit.text().strip() if base_edit is not None else ""
        profiles_text = (
            profiles_edit.text().strip() if profiles_edit is not base_edit else ""
        )
        if not profiles_text:
            profiles_text = "%BASE_DIR%/profiles"
        profiles_text = profiles_text.replace("%BASE_DIR%", base_text)
        profiles_path = Path(profiles_text)
        if not profiles_path.is_absolute() and base_text:
            profiles_path = Path(base_text) / profiles_path
        if not profiles_path.is_absolute():
            qInfo(
                "Elden Ring MO2 Save Isolation: the new instance's profile path "
                "could not be resolved; configure its mode in Tools > Elden Ring "
                "Save isolation."
            )
            return

        default_profile_path = profiles_path / "Default"
        source_save_path = None
        relative_save_path = None
        card = dialog.findChild(QWidget, self.CreateInstanceCardName)
        copy_checkbox = (
            card.findChild(QCheckBox, self.CreateInstanceSaveCopyCheckboxName)
            if card is not None
            else None
        )
        source_combo = (
            card.findChild(QComboBox, self.CreateInstanceSaveSourceComboName)
            if card is not None
            else None
        )
        game_save_profile_name = None
        game_save_profile_checkbox = (
            card.findChild(
                QCheckBox, self.CreateInstanceGameSaveProfileCheckboxName
            )
            if card is not None
            else None
        )
        game_save_profile_name_edit = (
            card.findChild(
                QLineEdit, self.CreateInstanceGameSaveProfileNameEditName
            )
            if card is not None
            else None
        )
        if (
            game_save_profile_checkbox is not None
            and game_save_profile_checkbox.isChecked()
            and mode in {self.ProfileIsolated, self.InstanceShared}
        ):
            requested_name = (
                game_save_profile_name_edit.text()
                if game_save_profile_name_edit is not None
                else ""
            )
            try:
                game_save_profile_name = self._validated_save_profile_name(
                    requested_name
                )
            except ValueError:
                game_save_profile_name = self._default_save_profile_name(dialog)
                qInfo(
                    "Elden Ring MO2 Save Isolation: the named game save profile "
                    f"had no valid name; using '{game_save_profile_name}'."
                )

        if (
            copy_checkbox is not None
            and copy_checkbox.isChecked()
            and copy_checkbox.isEnabled()
        ):
            selected_data = (
                source_combo.currentData() if source_combo is not None else None
            )
            if isinstance(selected_data, (tuple, list)) and len(selected_data) == 2:
                candidate_path, candidate_relative = selected_data
                relative_path = Path(str(candidate_relative))
                if (
                    isinstance(candidate_path, str)
                    and candidate_path
                    and not relative_path.is_absolute()
                    and ".." not in relative_path.parts
                    and relative_path.suffix.casefold() in self.StartingSaveSuffixes
                ):
                    source_save_path = candidate_path
                    relative_save_path = relative_path.as_posix()
                else:
                    qInfo(
                        "Elden Ring MO2 Save Isolation: the selected save path "
                        "was invalid; the new profile will be created without "
                        "copying a save."
                    )
            else:
                qInfo(
                    "Elden Ring MO2 Save Isolation: no save was selected; the "
                    "new profile will be created without copying a save."
                )
        try:
            self._queue_pending_mode(
                default_profile_path,
                mode,
                source_save_path,
                relative_save_path,
                game_save_profile_name,
                ",".join(
                    suffix.lstrip(".")
                    for suffix in self._create_instance_save_suffixes(dialog)
                ),
            )
        except (OSError, UnicodeError, ValueError) as error:
            qInfo(
                "Elden Ring MO2 Save Isolation: could not queue the new instance "
                f"save mode: {error}"
            )
            return

        qInfo(
            "Elden Ring MO2 Save Isolation: queued "
            f"'{mode}' for the new instance profile at '{default_profile_path}'."
        )
        if game_save_profile_name:
            qInfo(
                "Elden Ring MO2 Save Isolation: queued named game save profile "
                f"'{game_save_profile_name}' for the new instance."
            )
        if source_save_path is not None:
            qInfo(
                "Elden Ring MO2 Save Isolation: queued one selected save "
                f"from '{source_save_path}' for the new instance."
            )

    @staticmethod
    def _normalized_path(path: Path) -> str:
        try:
            return os.path.normcase(os.path.normpath(str(path.resolve())))
        except (OSError, RuntimeError):
            return os.path.normcase(os.path.abspath(str(path)))

    @staticmethod
    def _pending_modes_path() -> Path:
        """Queued choices for instances that have not started yet. They live
        outside every instance: a folder beside the new instance's profiles
        would be listed by MO2 as a profile, and MO2 would then not create
        the Default profile the choice is meant for."""
        local_appdata = os.environ.get("LOCALAPPDATA")
        if local_appdata:
            root = Path(local_appdata) / "MO2 Revamped"
        else:
            try:
                # MO2 Revamped: this file is in plugins/eldenring_mo2_tools
                root = Path(__file__).resolve().parents[2]
            except (OSError, RuntimeError, IndexError):
                root = Path(__file__).parents[1]
        return root / "EldenRingMO2SaveIsolation" / EldenRingMo2SaveIsolation.PendingModesFilename

    @staticmethod
    def _legacy_pending_modes_path(profile_directory: Path | None) -> Path | None:
        # earlier builds kept the queue in <profiles>/EldenRingMO2SaveIsolation
        if profile_directory is None:
            return None
        return (
            profile_directory.parent
            / "EldenRingMO2SaveIsolation"
            / EldenRingMo2SaveIsolation.PendingModesFilename
        )

    def _read_pending_file(self, pending_path: Path) -> list[dict[str, str]]:
        try:
            data = json.loads(pending_path.read_text(encoding="utf-8"))
        except (OSError, UnicodeError, json.JSONDecodeError):
            return []
        if not isinstance(data, list):
            return []
        return [
            item
            for item in data
            if isinstance(item, dict)
            and isinstance(item.get("profile_path"), str)
            and item.get("mode") in {self.ProfileIsolated, self.InstanceShared, self.GlobalShared}
        ]

    def _read_pending_modes(
        self, profile_directory: Path | None = None
    ) -> list[dict[str, str]]:
        entries = self._read_pending_file(self._pending_modes_path())
        legacy_path = self._legacy_pending_modes_path(profile_directory)
        if legacy_path is not None:
            known = {self._normalized_path(Path(item["profile_path"])) for item in entries}
            for item in self._read_pending_file(legacy_path):
                if self._normalized_path(Path(item["profile_path"])) not in known:
                    entries.append(item)
        return entries

    def _write_pending_modes(
        self,
        entries: list[dict[str, str]],
        profile_directory: Path | None = None,
    ) -> None:
        pending_path = self._pending_modes_path()
        pending_path.parent.mkdir(parents=True, exist_ok=True)
        temporary_path = None
        try:
            with tempfile.NamedTemporaryFile(
                mode="w",
                encoding="utf-8",
                newline="",
                prefix=f".{pending_path.name}.",
                suffix=".tmp",
                dir=pending_path.parent,
                delete=False,
            ) as stream:
                temporary_path = Path(stream.name)
                json.dump(entries, stream, indent=2)
                stream.write("\n")
            os.replace(temporary_path, pending_path)
        finally:
            if temporary_path is not None and temporary_path.exists():
                temporary_path.unlink()
        self._remove_legacy_pending_modes(profile_directory)

    def _remove_legacy_pending_modes(self, profile_directory: Path | None) -> None:
        # its entries are now in the shared queue; the folder only made MO2
        # show a profile that is not one
        legacy_path = self._legacy_pending_modes_path(profile_directory)
        if legacy_path is None:
            return
        try:
            legacy_path.unlink(missing_ok=True)
            legacy_path.parent.rmdir()
        except OSError:
            pass

    def _queue_pending_mode(
        self,
        profile_directory: Path,
        mode: str,
        source_save_path: str | None = None,
        relative_save_path: str | None = None,
        game_save_profile_name: str | None = None,
        save_formats: str | None = None,
    ) -> None:
        if mode not in {self.ProfileIsolated, self.InstanceShared, self.GlobalShared}:
            raise ValueError(_tr("Unknown Elden Ring save mode."))
        key = self._normalized_path(profile_directory)
        entries = [
            item
            for item in self._read_pending_modes(profile_directory)
            if self._normalized_path(Path(item["profile_path"])) != key
        ]
        entry = {"profile_path": str(profile_directory), "mode": mode}
        if source_save_path and relative_save_path:
            entry["save_source_path"] = source_save_path
            entry["save_relative_path"] = relative_save_path
        if game_save_profile_name:
            entry["game_save_profile_name"] = self._validated_save_profile_name(
                game_save_profile_name
            )
        if save_formats is not None:
            entry["save_formats"] = save_formats
        entries.append(entry)
        self._write_pending_modes(entries, profile_directory)

    @classmethod
    def _queued_save_source_root(cls, pending_item: dict[str, str]) -> Path:
        suffixes = cls.StartingSaveSuffixes
        source_path = Path(pending_item["save_source_path"])
        relative_path = Path(pending_item["save_relative_path"])
        if (
            relative_path.is_absolute()
            or not relative_path.parts
            or ".." in relative_path.parts
            or relative_path.suffix.casefold() not in suffixes
        ):
            raise ValueError(_tr("The queued save's relative path is invalid."))
        if (
            source_path.suffix.casefold() != relative_path.suffix.casefold()
            or cls._is_reparse_point(source_path)
            or not source_path.is_file()
        ):
            raise FileNotFoundError(
                _tr("The selected save is no longer available: {path}").format(path=source_path)
            )
        resolved_source = source_path.resolve(strict=True)
        if len(relative_path.parts) > len(resolved_source.parts) - 1:
            raise ValueError(_tr("The queued save's source folder could not be resolved."))
        source_root = resolved_source.parents[len(relative_path.parts) - 1]
        try:
            actual_relative_path = resolved_source.relative_to(source_root)
        except ValueError as error:  # pragma: no cover  # source_root is a parent of resolved_source, so relative_to cannot fail
            raise ValueError(_tr("The queued save is outside its source folder.")) from error
        if actual_relative_path.as_posix().casefold() != relative_path.as_posix().casefold():
            raise ValueError(_tr("The queued save's source path no longer matches."))
        return source_root

    def _copy_queued_save_to_profile(
        self, profile_directory: Path, mode: str, pending_item: dict[str, str]
    ) -> str:
        suffixes = self.StartingSaveSuffixes
        source_path = Path(pending_item["save_source_path"])
        relative_path = Path(pending_item["save_relative_path"])
        if (
            # rooted (\x\ER0000.sl2) is not absolute on Windows, but the
            # destination would then be at the drive's root
            relative_path.anchor
            or ".." in relative_path.parts
            or relative_path.suffix.casefold() not in suffixes
        ):
            raise ValueError(_tr("The queued save's relative path is invalid."))
        if (
            source_path.suffix.casefold() != relative_path.suffix.casefold()
            or self._is_reparse_point(source_path)
            or not source_path.is_file()
        ):
            raise FileNotFoundError(
                _tr("The selected save is no longer available: {path}").format(path=source_path)
            )
        source_path = source_path.resolve(strict=True)

        if mode == self.GlobalShared:
            # the global route is the real Steam folder: the new instance
            # does not write into it
            return "global"
        if mode == self.InstanceShared:
            destination_root = self._instance_shared_directory_from_path(profile_directory)
        elif mode == self.GlobalShared:
            destination_root = self._global_save_directory()  # pragma: no cover  # the global mode returned above
        else:
            destination_root = profile_directory / "saves"
        destination_path = (
            destination_root
            / relative_path.parent
            / f"{_game()['stem']}{relative_path.suffix.casefold()}"
        )

        if self._normalized_path(source_path) == self._normalized_path(destination_path):
            return "same"
        if os.path.lexists(destination_path):
            if (
                self._is_reparse_point(destination_path)
                or not destination_path.is_file()
            ):
                raise FileExistsError(
                    _tr("The destination exists and is not a regular save file: "
                    "{path}").format(path=destination_path)
                )
            if self._same_file_contents(source_path, destination_path):
                return "identical"
            raise FileExistsError(
                _tr("A different save already exists at the destination; it was "
                "left unchanged: {path}").format(path=destination_path)
            )

        parent_path = destination_path.parent
        while parent_path == destination_root or destination_root in parent_path.parents:
            if os.path.lexists(parent_path) and self._is_reparse_point(parent_path):
                raise OSError(
                    _tr("The destination save folder contains a link or reparse point: "
                    "{path}").format(path=parent_path)
                )
            if parent_path == destination_root:
                break
            parent_path = parent_path.parent
        destination_path.parent.mkdir(parents=True, exist_ok=True)
        temporary_path = None
        try:
            with tempfile.NamedTemporaryFile(
                prefix=f".{destination_path.name}.",
                suffix=".copying",
                dir=destination_path.parent,
                delete=False,
            ) as temporary_file:
                temporary_path = Path(temporary_file.name)
            shutil.copy2(source_path, temporary_path)
            try:
                # Windows rename fails if the destination appeared after the
                # first check. On other platforms, a hard link gives the same
                # no-overwrite publication behavior.
                if os.name == "nt":
                    os.rename(temporary_path, destination_path)
                else:
                    os.link(temporary_path, destination_path)  # pragma: no cover  # non-Windows branch
            except FileExistsError:
                if (
                    destination_path.is_file()
                    and not self._is_reparse_point(destination_path)
                    and self._same_file_contents(source_path, destination_path)
                ):
                    return "identical"
                raise FileExistsError(
                    _tr("A save appeared at the destination during copying and was "
                    "left unchanged: {path}").format(path=destination_path)
                )
        finally:
            if temporary_path is not None:
                try:
                    temporary_path.unlink(missing_ok=True)
                except OSError:
                    pass
        # the game's own fallback copy comes along, as with a transfer: a first
        # save that gets corrupted can then still be recovered from it
        self._copy_queued_save_bak(source_path, destination_path, destination_root)
        return "copied"

    def _copy_queued_save_bak(
        self, source_path: Path, destination_path: Path, destination_root: Path | None = None
    ) -> None:
        """Copies <save>.bak beside the copied save, never over a file; a
        problem leaves the save copied without it. The destination had no save
        (the copy was just made): a .bak already there is an old one of
        another character, and it is moved aside first, to the route's
        "<route> Backups/replaced/<now>" folder, as a restore keeps the saves
        it replaces. Without destination_root it stays and nothing is copied."""
        source_bak = source_path.with_name(source_path.name + ".bak")
        destination_bak = destination_path.with_name(destination_path.name + ".bak")
        try:
            if not source_bak.is_file() or self._is_reparse_point(source_bak):
                return
            if os.path.lexists(destination_bak):
                if (
                    destination_root is None
                    or self._is_reparse_point(destination_bak)
                    or not destination_bak.is_file()
                    or self._contents_match(source_bak, destination_bak)
                ):
                    return
                relative = destination_bak.relative_to(destination_root)
                replaced_root = destination_root.parent / f"{destination_root.name} Backups" / "replaced"
                stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
                replaced = replaced_root / stamp
                suffix = 2
                while replaced.exists():
                    replaced = replaced_root / f"{stamp}-{suffix}"
                    suffix += 1
                kept = replaced.joinpath(*relative.parts)
                kept.parent.mkdir(parents=True, exist_ok=True)
                shutil.move(str(destination_bak), str(kept))
                qInfo(
                    f"Elden Ring MO2 Save Isolation: moved the old '{destination_bak}' "
                    f"aside to '{kept}' before copying the starting save's .bak."
                )
        except (OSError, ValueError) as error:
            qInfo(
                "Elden Ring MO2 Save Isolation: the starting save was copied, but "
                f"its .bak was not: {error}"
            )
            return
        temporary_path = None
        try:
            with tempfile.NamedTemporaryFile(
                prefix=f".{destination_bak.name}.",
                suffix=".copying",
                dir=destination_bak.parent,
                delete=False,
            ) as temporary_file:
                temporary_path = Path(temporary_file.name)
            shutil.copy2(source_bak, temporary_path)
            # no overwrite, as for the save itself
            if os.name == "nt":
                os.rename(temporary_path, destination_bak)
            else:
                os.link(temporary_path, destination_bak)  # pragma: no cover  # non-Windows branch
        except OSError as error:
            qInfo(
                "Elden Ring MO2 Save Isolation: the starting save was copied, but "
                f"its .bak was not: {error}"
            )
        finally:
            if temporary_path is not None:
                try:
                    temporary_path.unlink(missing_ok=True)
                except OSError:
                    pass

    def _discard_pending_mode(self, profile_directory: Path) -> None:
        # the user chose a route by hand: a waiting wizard choice must not undo it
        key = self._normalized_path(profile_directory)
        try:
            pending = self._read_pending_modes(profile_directory)
            remaining = [
                item for item in pending
                if self._normalized_path(Path(item["profile_path"])) != key
            ]
            if len(remaining) != len(pending):
                self._write_pending_modes(remaining, profile_directory)
                qInfo("Elden Ring MO2 Save Isolation: dropped the waiting wizard choice for this profile.")
        except (OSError, UnicodeError, ValueError) as error:
            qInfo(f"Elden Ring MO2 Save Isolation: could not update pending choices: {error}")

    def _notify_later(self, title: str, message: str) -> None:
        # out of the dialog refresh this is called from: a message box runs
        # its own event loop
        QTimer.singleShot(0, lambda: self._show_notice(None, title, message, "warning"))

    def _apply_pending_mode_to_active_profile(self) -> None:
        profile = self.__organizer.profile()
        if profile is None:
            return

        profile_directory = Path(profile.absolutePath())
        active_path = self._normalized_path(profile_directory)
        pending = self._read_pending_modes(profile_directory)
        remaining = []
        changed = False
        save_not_copied = ""
        for item in pending:
            if self._normalized_path(Path(item["profile_path"])) != active_path:
                remaining.append(item)
                continue
            if active_path in self.__pending_applied_paths:
                changed = True
                continue
            # a running game, or Steam saves still set aside by an unfinished
            # launch, would give the wrong save or none: it waits for later
            blocked = (
                self._transfer_blocked_reason()
                if item.get("save_source_path") and item.get("mode") != self.GlobalShared
                else ""
            )
            if blocked:
                remaining.append(item)
                # the route is chosen now, or the first launch would play from
                # another one; only the copy waits
                try:
                    self._save_mode_directory(
                        profile_directory, item["mode"], save_formats=item.get("save_formats")
                    )
                except (OSError, UnicodeError, configparser.Error, ValueError) as error:
                    qInfo(
                        "Elden Ring MO2 Save Isolation: could not store the "
                        f"pending save mode: {error}"
                    )
                if active_path not in self.__pending_wait_reported:
                    self.__pending_wait_reported.add(active_path)
                    qInfo(f"Elden Ring MO2 Save Isolation: the queued save waits: {blocked}")
                    self._notify_later(
                        _tr("Starting save not copied yet"),
                        _tr("{reason}\n\nMO2 tries again the next time this profile loads.").format(
                            reason=blocked
                        ),
                    )
                continue
            try:
                mode = item["mode"]
                save_profile_name = self._validated_save_profile_name(
                    item.get("game_save_profile_name", "")
                ) if item.get("game_save_profile_name") else ""
                selected_save_profile_id = ""

                if save_profile_name and mode in {
                    self.ProfileIsolated,
                    self.InstanceShared,
                }:
                    existing_profile = next(
                        (
                            (profile_id, name)
                            for profile_id, name in self._read_named_save_profiles(
                                profile_directory, mode
                            )
                            if name.casefold() == save_profile_name.casefold()
                        ),
                        None,
                    )
                    if existing_profile is not None:
                        selected_save_profile_id = existing_profile[0]
                        if item.get("save_source_path"):
                            qInfo(
                                "Elden Ring MO2 Save Isolation: a game save profile "
                                f"named '{save_profile_name}' already exists; it was "
                                "kept unchanged and the selected source save was not imported."
                            )
                            save_not_copied = _tr(
                                "A game save profile named '{0}' already exists; "
                                "MO2 kept it as it was."
                            ).format(save_profile_name)
                    else:
                        source_path = None
                        source_root = None
                        if item.get("save_source_path") and item.get(
                            "save_relative_path"
                        ):
                            try:
                                source_root = self._queued_save_source_root(item)
                                source_path = Path(item["save_source_path"])
                            except (OSError, ValueError) as error:
                                # the profile is still created, empty, so the
                                # chosen mode is not held back by a lost save
                                qInfo(
                                    "Elden Ring MO2 Save Isolation: the selected "
                                    f"save was not imported: {error}"
                                )
                                save_not_copied = str(error)
                        selected_save_profile_id = self._create_named_save_profile(
                            profile_directory,
                            mode,
                            save_profile_name,
                            source_path,
                            source_root,
                        )
                        qInfo(
                            "Elden Ring MO2 Save Isolation: created named game save "
                            f"profile '{save_profile_name}' for the new instance."
                        )

                    self._save_mode_directory(
                        profile_directory,
                        mode,
                        selected_save_profile_id,
                        item.get("save_formats"),
                    )
                else:
                    if save_profile_name and mode == self.GlobalShared:
                        qInfo(
                            "Elden Ring MO2 Save Isolation: named game save profiles "
                            "are unavailable in global Steam mode; using the standard "
                            "global save route."
                        )
                    self._save_mode_directory(
                        profile_directory, mode, save_formats=item.get("save_formats")
                    )

                changed = True
                self.__pending_applied_paths.add(active_path)
                self.__pending_error_reported.discard(active_path)
                qInfo(
                    "Elden Ring MO2 Save Isolation: applied the selected save "
                    f"mode to new profile '{profile.name()}'."
                )

                if (
                    not save_profile_name
                    and item.get("save_source_path")
                    and item.get("save_relative_path")
                ):
                    try:
                        result = self._copy_queued_save_to_profile(
                            profile_directory, mode, item
                        )
                        if result == "copied":
                            qInfo(
                                "Elden Ring MO2 Save Isolation: copied one "
                                "selected save into the new instance."
                            )
                        elif result == "global":
                            qInfo(
                                "Elden Ring MO2 Save Isolation: the new instance "
                                "uses the Steam saves directly; nothing was copied "
                                "into the Steam folder."
                            )
                        elif result == "identical":
                            qInfo(
                                "Elden Ring MO2 Save Isolation: the destination "
                                "already has the same save; no duplicate "
                                "copy was made."
                            )
                        else:
                            qInfo(
                                "Elden Ring MO2 Save Isolation: the selected "
                                "save already points to the new instance's "
                                "destination; no copy was needed."
                            )
                    except (OSError, UnicodeError, ValueError) as error:
                        qInfo(
                            "Elden Ring MO2 Save Isolation: the new instance "
                            f"was created, but its selected save was not copied: {error}"
                        )
                        save_not_copied = str(error)
            except (OSError, UnicodeError, configparser.Error, ValueError) as error:
                # nothing was applied: the item stays queued and is tried again
                save_not_copied = ""
                if active_path not in self.__pending_error_reported:
                    qInfo(
                        "Elden Ring MO2 Save Isolation: could not apply the "
                        f"pending save mode: {error}"
                    )
                    self.__pending_error_reported.add(active_path)
                remaining.append(item)

        if save_not_copied:
            self._notify_later(
                _tr("Starting save not copied"),
                _tr("The new instance was created, but the save you chose could not be "
                    "copied into it.\n\n{error}").format(error=save_not_copied),
            )

        if changed or len(remaining) != len(pending):
            if active_path in self.__pending_cleanup_failed_paths:
                return
            try:
                self._write_pending_modes(remaining, profile_directory)
            except (OSError, UnicodeError, ValueError) as error:
                self.__pending_cleanup_failed_paths.add(active_path)
                qInfo(
                    "Elden Ring MO2 Save Isolation: could not update pending "
                    f"instance choices: {error}"
                )

    def _watch_create_game_buttons(self, dialog) -> None:
        games_container = dialog.findChild(QWidget, "games")
        if games_container is None:
            return
        for button in games_container.findChildren(QCommandLinkButton):
            if not button.isCheckable() or button.property(
                "_eldenRingSaveUiWatchConnected"
            ):
                continue
            button.setProperty("_eldenRingSaveUiWatchConnected", True)
            button.clicked.connect(
                lambda _checked=False, target=dialog: QTimer.singleShot(
                    0, lambda: self._sync_create_instance_dialog(target)
                )
            )

    def _refresh_create_instance_page(self, dialog) -> None:
        try:
            if not dialog.isVisible():
                return
        except RuntimeError:
            return
        # MO2 populates the game cards when their stacked page is activated.
        # Reattach to those newly created buttons, then synchronize the save
        # controls after the page's activation has finished.
        self._watch_create_game_buttons(dialog)
        self._sync_create_instance_dialog(dialog)

    def _watch_create_instance_pages(self, dialog) -> None:
        pages = dialog.findChild(QStackedWidget, "pages")
        if pages is None or dialog.property("_eldenRingSaveUiPageWatchConnected"):
            return
        dialog.setProperty("_eldenRingSaveUiPageWatchConnected", True)
        pages.currentChanged.connect(
            lambda _index, target=dialog: QTimer.singleShot(
                0,
                lambda target=target: self._refresh_create_instance_page(target),
            )
        )

    @staticmethod
    def _relayout_dialog(dialog, changed) -> None:
        # the layout holding the hidden card runs first: its parent's cached
        # size only changes then, and adjustSize asks for that one
        holder = changed.parentWidget() if changed is not None else None
        if holder is not None and holder.layout() is not None:
            holder.layout().activate()
        layout = dialog.layout()
        if layout is not None:
            layout.invalidate()
            layout.activate()
        dialog.adjustSize()

    def _sync_profile_input_dialog(self, dialog) -> bool:
        default_ini_checkbox = dialog.findChild(QCheckBox, "defaultSettingsBox")
        if default_ini_checkbox is None:
            return False
        settings_card = dialog.findChild(QFrame, "profileSettingsCard")
        # the Fluent layout renames the subtitle as the content dialogs' text
        subtitle = dialog.findChild(QLabel, "fluentDialogText") or dialog.findChild(
            QLabel, "profilePageSubtitle"
        )

        should_hide = (
            self._dialog_ui_enabled() and self._active_instance_is_elden_ring()
        )
        original_visible = default_ini_checkbox.property(
            "_eldenRingOriginalDefaultIniVisible"
        )
        if should_hide:
            if original_visible is None:
                default_ini_checkbox.setProperty(
                    "_eldenRingOriginalDefaultIniVisible",
                    not default_ini_checkbox.isHidden(),
                )
            if not default_ini_checkbox.isHidden():
                default_ini_checkbox.hide()
                # its card holds only this option and its explanation; the
                # create subtitle (the card shows only then) then no longer
                # offers a choice of game settings
                card_shown = settings_card is not None and not settings_card.isHidden()
                if settings_card is not None:
                    settings_card.hide()
                if card_shown and subtitle is not None:
                    subtitle.setProperty("_eldenRingOriginalSubtitle", subtitle.text())
                    subtitle.setText(_tr("Name this profile."))
                self._relayout_dialog(dialog, settings_card)
        elif original_visible is not None:
            default_ini_checkbox.setVisible(bool(original_visible))
            if settings_card is not None:
                settings_card.setVisible(bool(original_visible))
            if subtitle is not None:
                original_subtitle = subtitle.property("_eldenRingOriginalSubtitle")
                if original_subtitle:
                    subtitle.setText(original_subtitle)
                    subtitle.setProperty("_eldenRingOriginalSubtitle", None)
            default_ini_checkbox.setProperty(
                "_eldenRingOriginalDefaultIniVisible", None
            )
            self._relayout_dialog(dialog, settings_card)
        return True

    def _sync_create_instance_dialog(self, dialog) -> None:
        save_checkbox = dialog.findChild(QCheckBox, "profileSavesCheckbox")
        if save_checkbox is None:
            return
        enabled = self._dialog_ui_enabled()
        is_elden_ring_create = self._is_elden_ring_create_dialog(dialog)
        if enabled and is_elden_ring_create:
            self._inject_create_instance_dialog(dialog, save_checkbox)
        elif dialog.property("_eldenRingSaveUiInjected"):
            self._restore_native_dialog(dialog)

    def _refresh_mo2_dialogs(self, preferred_dialog=None) -> None:
        if self.__refreshing_dialogs:
            return
        if preferred_dialog is not None:
            try:
                if not preferred_dialog.isVisible():
                    return
            except RuntimeError:
                # The dialog may have closed before the queued layout refresh.
                return
        self.__refreshing_dialogs = True
        try:
            if preferred_dialog is None:
                self._apply_pending_mode_to_active_profile()
            application = QApplication.instance()
            if application is None:
                return

            enabled = self._dialog_ui_enabled()
            dialogs = (
                [preferred_dialog]
                if isinstance(preferred_dialog, QDialog)
                else application.topLevelWidgets()
            )
            for dialog in dialogs:
                if not isinstance(dialog, QDialog):
                    continue
                if preferred_dialog is None and not dialog.isVisible():
                    continue

                if self._sync_profile_input_dialog(dialog):
                    continue

                profile_list = dialog.findChild(QListWidget, "profilesList")
                local_saves_checkbox = dialog.findChild(QCheckBox, "localSavesBox")
                if profile_list is not None and local_saves_checkbox is not None:
                    if enabled and self._active_instance_is_elden_ring():
                        if not dialog.property("_eldenRingSaveUiInjected"):
                            native_transfer = dialog.findChild(
                                QPushButton, "transferButton"
                            )
                            if native_transfer is not None:
                                native_transfer.setProperty(
                                    "_eldenRingOriginalTransferVisible",
                                    not native_transfer.isHidden(),
                                )
                                native_transfer.setProperty(
                                    "_eldenRingOriginalTransferEnabled",
                                    native_transfer.isEnabled(),
                                )
                                native_transfer.hide()
                            for checkbox in (
                                local_saves_checkbox,
                                dialog.findChild(QCheckBox, "localIniFilesBox"),
                                dialog.findChild(QCheckBox, "invalidationBox"),
                            ):
                                self._hide_native_checkbox(checkbox)
                            dialog.setProperty("_eldenRingSaveUiInjected", True)
                            dialog.setProperty("_eldenRingSaveUiProfilesToolOnly", True)
                    elif dialog.property("_eldenRingSaveUiInjected"):
                        self._restore_native_dialog(dialog)
                    continue

                self._watch_create_instance_pages(dialog)
                self._watch_create_game_buttons(dialog)
                save_checkbox = dialog.findChild(QCheckBox, "profileSavesCheckbox")
                if save_checkbox is None:
                    continue

                # When Elden Ring is selected this native widget is deliberately
                # hidden. Keep checking the wizard so changing to another game
                # restores MO2's own controls straight away.
                if (
                    not save_checkbox.isVisible()
                    and not dialog.property("_eldenRingSaveUiInjected")
                    and preferred_dialog is None
                ):
                    continue
                self._sync_create_instance_dialog(dialog)
        except Exception:
            qInfo(
                "Elden Ring MO2 Save Isolation: dialog refresh failed:\n"
                + traceback.format_exc()
            )
        finally:
            self.__refreshing_dialogs = False

    @staticmethod
    def _profile_directory(profile) -> Path:
        return Path(profile.absolutePath())

    @classmethod
    def _profile_save_directory(cls, profile) -> Path:
        return cls._profile_directory(profile) / "saves"

    @classmethod
    def _instance_shared_directory_from_path(cls, profile_directory: Path) -> Path:
        # The folder belongs to the MO2 instance. Earlier builds put it beside
        # the profiles folder, which is the same place unless the profiles
        # path was customised (two instances could then share it); such a
        # folder that already holds saves is kept so nothing goes missing.
        # The same rule as the game plugin's instance_shared_directory().
        legacy = profile_directory.parent.parent / _game()["shared"]
        base = cls._path_instance_base
        if base is None:
            return legacy
        anchored = base / _game()["shared"]
        if os.path.normcase(os.path.abspath(anchored)) == os.path.normcase(os.path.abspath(legacy)):
            return anchored
        try:
            anchored_used = anchored.is_dir() and any(anchored.iterdir())
            if not anchored_used and legacy.is_dir() and any(legacy.iterdir()):
                return legacy
        except OSError:
            pass
        return anchored

    @classmethod
    def _instance_shared_directory(cls, profile) -> Path:
        return cls._instance_shared_directory_from_path(
            cls._profile_directory(profile)
        )

    @staticmethod
    def _global_save_directory() -> Path:
        appdata = os.environ.get("APPDATA")
        if not appdata:
            appdata = str(Path.home() / "AppData" / "Roaming")
        return Path(appdata) / _game()["save_dir"]

    @classmethod
    def _read_mode(cls, profile) -> str:
        directory = cls._profile_directory(profile)
        mode = cls._read_mode_directory(directory)
        if mode == cls.ProfileIsolated:
            # no valid stored mode: MO2 and the game plugin follow the
            # profile's LocalSaves setting (the Steam saves when it is off)
            try:
                stored = cls._read_save_config_directory(directory).get(
                    "Saves", "mode", fallback=""
                ).strip().lower()
            except (OSError, UnicodeError, configparser.Error, ValueError):
                stored = ""
            if stored not in {cls.ProfileIsolated, cls.InstanceShared, cls.GlobalShared}:
                try:
                    if not profile.localSavesEnabled():
                        return cls.GlobalShared
                except (AttributeError, RuntimeError):
                    pass
        return mode

    def _effective_mode_directory(self, profile_directory: Path) -> str:
        """The route a profile really uses. For the active profile that
        follows MO2's profile-specific saves when no mode is stored, as the
        game plugin does; other profiles are known by their file alone."""
        try:
            profile = self.__organizer.profile()
            if profile is not None and self._normalized_path(
                Path(profile.absolutePath())
            ) == self._normalized_path(profile_directory):
                return self._read_mode(profile)
        except (AttributeError, RuntimeError):
            pass
        return self._read_mode_directory(profile_directory)

    @classmethod
    def _read_save_config_directory(
        cls, profile_directory: Path
    ) -> configparser.ConfigParser:
        config = configparser.ConfigParser(interpolation=None)
        config_path = profile_directory / cls.ConfigFilename
        try:
            with config_path.open("r", encoding="utf-8-sig") as stream:
                config.read_file(stream)
        except FileNotFoundError:
            # A profile can be created before its first save-route setting.
            # Preserve that case while allowing permission and parse failures
            # to reach the caller instead of treating an existing INI as empty.
            pass
        return config

    @classmethod
    def _read_mode_directory(cls, profile_directory: Path) -> str:
        try:
            config = cls._read_save_config_directory(profile_directory)
            mode = config.get("Saves", "mode", fallback=cls.ProfileIsolated).strip().lower()
        except (OSError, UnicodeError, configparser.Error, ValueError) as error:
            qInfo(
                "Elden Ring MO2 Save Isolation: could not read the saved route "
                f"for '{profile_directory}'; using profile mode: {error}"
            )
            mode = cls.ProfileIsolated
        allowed = {cls.ProfileIsolated, cls.InstanceShared, cls.GlobalShared}
        return mode if mode in allowed else cls.ProfileIsolated

    @classmethod
    def _save_mode(cls, profile, mode: str, save_profile_id: str | None = None) -> None:
        cls._save_mode_directory(cls._profile_directory(profile), mode, save_profile_id)

    @classmethod
    def _save_mode_directory(
        cls,
        profile_directory: Path,
        mode: str,
        save_profile_id: str | None = None,
        save_formats: str | None = None,
    ) -> None:
        if mode not in {cls.ProfileIsolated, cls.InstanceShared, cls.GlobalShared}:
            raise ValueError(_tr("Unknown Elden Ring save mode."))
        if not profile_directory.is_dir():
            raise FileNotFoundError(
                _tr("The selected MO2 profile folder was not found:\n{path}").format(path=profile_directory)
            )

        config = cls._read_save_config_directory(profile_directory)
        config_path = profile_directory / cls.ConfigFilename
        if not config.has_section("Saves"):
            config.add_section("Saves")
        config.set("Saves", "mode", mode)
        if save_formats is not None:
            # the save types chosen when the instance was created
            config.set("Saves", "formats", save_formats)
        if save_profile_id is not None:
            key = cls._save_profile_key(mode)
            if key is not None:
                normalized_id = cls._valid_save_profile_id(save_profile_id)
                if save_profile_id and not normalized_id:
                    raise ValueError(_tr("The selected named save profile is invalid."))
                config.set("Saves", key, normalized_id)

        temporary_path = None
        try:
            with tempfile.NamedTemporaryFile(
                mode="w",
                encoding="utf-8",
                newline="",
                prefix=f".{config_path.name}.",
                suffix=".tmp",
                dir=config_path.parent,
                delete=False,
            ) as stream:
                temporary_path = Path(stream.name)
                config.write(stream)
            os.replace(temporary_path, config_path)
        finally:
            if temporary_path is not None and temporary_path.exists():
                temporary_path.unlink()
    @classmethod
    def _valid_save_profile_id(cls, profile_id: str) -> str:
        normalized = str(profile_id).strip().lower()
        if len(normalized) != 32 or any(
            character not in "0123456789abcdef" for character in normalized
        ):
            return ""
        return normalized

    @classmethod
    def _save_profile_key(cls, mode: str) -> str | None:
        if mode == cls.ProfileIsolated:
            return cls.ProfileSaveProfileKey
        if mode == cls.InstanceShared:
            return cls.InstanceSaveProfileKey
        return None

    @classmethod
    def _read_save_profile_id_directory(
        cls, profile_directory: Path, mode: str
    ) -> str:
        key = cls._save_profile_key(mode)
        if key is None:
            return ""
        try:
            config = cls._read_save_config_directory(profile_directory)
            value = config.get("Saves", key, fallback="")
        except (OSError, UnicodeError, configparser.Error, ValueError):
            return ""
        return cls._valid_save_profile_id(value)

    @classmethod
    def _save_profiles_root_directory(
        cls, profile_directory: Path, mode: str
    ) -> Path | None:
        if mode == cls.ProfileIsolated:
            return profile_directory / cls.SaveProfilesDirectoryName
        if mode == cls.InstanceShared:
            return (
                cls._instance_shared_directory_from_path(profile_directory)
                / cls.SaveProfilesDirectoryName
            )
        return None

    @classmethod
    def _read_named_save_profiles(
        cls, profile_directory: Path, mode: str
    ) -> list[tuple[str, str]]:
        root = cls._save_profiles_root_directory(profile_directory, mode)
        if root is None or not root.is_dir() or cls._is_reparse_point(root):
            return []
        profiles = []
        try:
            candidates = sorted(root.iterdir(), key=lambda path: path.name.casefold())
        except OSError:
            return []
        for directory in candidates:
            profile_id = cls._valid_save_profile_id(directory.name)
            if (
                not profile_id
                or profile_id != directory.name
                or not directory.is_dir()
                or cls._is_reparse_point(directory)
            ):
                continue
            metadata_path = root / f"{profile_id}.json"
            if not metadata_path.is_file() or cls._is_reparse_point(metadata_path):
                continue
            try:
                metadata = json.loads(metadata_path.read_text(encoding="utf-8-sig"))
                name = cls._validated_save_profile_name(metadata.get("name"))
                if metadata.get("id") != profile_id:
                    continue
            except (OSError, UnicodeError, json.JSONDecodeError, ValueError, AttributeError):
                continue
            profiles.append((profile_id, name))
        return sorted(profiles, key=lambda item: item[1].casefold())

    @staticmethod
    def _validated_save_profile_name(name: str) -> str:
        if not isinstance(name, str):
            raise ValueError(_tr("Enter a name for this game save profile."))
        cleaned = name.strip()
        if not cleaned or len(cleaned) > 64:
            raise ValueError(_tr("Use a name between 1 and 64 characters."))
        if any(ord(character) < 32 or ord(character) == 127 for character in cleaned):
            raise ValueError(_tr("The name cannot contain control characters."))
        return cleaned

    @classmethod
    def _save_directory_for_selection(
        cls, profile_directory: Path, mode: str, selected_id: str | None
    ) -> Path:
        if mode == cls.GlobalShared:
            return cls._global_save_directory()
        profile_id = (
            cls._valid_save_profile_id(selected_id)
            if selected_id is not None
            else cls._read_save_profile_id_directory(profile_directory, mode)
        )
        if mode == cls.InstanceShared:
            shared_root = cls._instance_shared_directory_from_path(profile_directory)
            if profile_id:
                return shared_root / cls.SaveProfilesDirectoryName / profile_id
            return shared_root
        if profile_id:
            return profile_directory / cls.SaveProfilesDirectoryName / profile_id
        return profile_directory / "saves"

    @classmethod
    def _active_save_directory_directory(
        cls, profile_directory: Path, mode: str
    ) -> Path:
        return cls._save_directory_for_selection(profile_directory, mode, None)

    @classmethod
    def _active_save_directory(cls, profile, mode: str) -> Path:
        return cls._active_save_directory_directory(cls._profile_directory(profile), mode)

    @classmethod
    def _populate_save_profile_combo(
        cls, combo: QComboBox, profile_directory: Path, mode: str, selected_id: str
    ) -> None:
        combo.blockSignals(True)
        combo.clear()
        if mode == cls.ProfileIsolated:
            default_label = _tr("Standard saves for this MO2 profile")
        elif mode == cls.InstanceShared:
            default_label = _tr("Default saves shared in this MO2 instance")
        else:
            default_label = _tr("Not used with global Steam saves")
        combo.addItem(default_label, "")
        profiles = cls._read_named_save_profiles(profile_directory, mode)
        for profile_id, name in profiles:
            combo.addItem(name, profile_id)
        normalized_id = cls._valid_save_profile_id(selected_id)
        index = combo.findData(normalized_id)
        missing_profile_id = ""
        if normalized_id and index < 0:
            index = combo.count()
            combo.addItem(_tr("Missing save profile ({id})").format(id=normalized_id[:8]), normalized_id)
            combo.setItemData(
                index,
                _tr("This saved selection has no matching profile folder. Choose an available profile."),
                Qt.ItemDataRole.ToolTipRole,
            )
            missing_profile_id = normalized_id
        combo.setCurrentIndex(max(0, index))
        combo.setProperty("_eldenRingMissingSaveProfileId", missing_profile_id)
        combo.setProperty("_eldenRingMissingSaveProfile", bool(missing_profile_id))
        combo.blockSignals(False)
        combo.setEnabled(mode in {cls.ProfileIsolated, cls.InstanceShared})

    @staticmethod
    def _is_missing_save_profile_selection(combo: QComboBox, selected_id: str) -> bool:
        missing_profile_id = str(
            combo.property("_eldenRingMissingSaveProfileId") or ""
        )
        return bool(missing_profile_id and selected_id == missing_profile_id)

    def _create_named_save_profile(
        self,
        profile_directory: Path,
        mode: str,
        name: str,
        source_path: Path | None = None,
        source_root: Path | None = None,
    ) -> str:
        clean_name = self._validated_save_profile_name(name)
        root = self._save_profiles_root_directory(profile_directory, mode)
        if root is None:
            raise ValueError(_tr("Named save profiles are unavailable in global Steam mode."))
        existing_names = {
            existing_name.casefold()
            for _profile_id, existing_name in self._read_named_save_profiles(
                profile_directory, mode
            )
        }
        if clean_name.casefold() in existing_names:
            raise ValueError(_tr("A save profile with this name already exists here."))

        root.mkdir(parents=True, exist_ok=True)
        if self._is_reparse_point(root):
            raise OSError(_tr("The save profile folder is a link and cannot be used: {path}").format(path=root))
        profile_id = uuid.uuid4().hex
        destination = root / profile_id
        if os.path.lexists(destination) or os.path.lexists(root / f"{profile_id}.json"):
            raise FileExistsError(_tr("A save profile with this identifier already exists."))

        temporary_directory = Path(tempfile.mkdtemp(prefix=f".{profile_id}.", dir=root))
        created_directory = False
        metadata_temporary = None
        try:
            if source_path is not None:
                if source_root is None:
                    raise ValueError(_tr("The selected save source has no known folder."))
                # the same extensions "Start from" lists
                known_suffixes = self._known_save_suffixes()
                if (
                    source_path.suffix.casefold() not in known_suffixes
                    or self._is_reparse_point(source_path)
                    or not source_path.is_file()
                ):
                    raise FileNotFoundError(
                        _tr("The selected save is no longer available: {path}").format(path=source_path)
                    )
                source_root_resolved = source_root.resolve(strict=True)
                source_path_resolved = source_path.resolve(strict=True)
                relative_path = source_path_resolved.relative_to(source_root_resolved)
                if (
                    relative_path.is_absolute()
                    or ".." in relative_path.parts
                    or relative_path.suffix.casefold() not in known_suffixes
                ):
                    raise ValueError(_tr("The selected save path is outside its source folder."))
                source_parent = source_path.parent
                while source_parent == source_root or source_root in source_parent.parents:
                    if self._is_reparse_point(source_parent):
                        raise OSError(
                            _tr("The selected save folder contains a link: {path}").format(path=source_parent)
                        )
                    if source_parent == source_root:
                        break
                    source_parent = source_parent.parent

                extension = relative_path.suffix.lower()
                canonical_relative = relative_path.parent / f"{_game()['stem']}{extension}"
                canonical_path = temporary_directory / canonical_relative
                canonical_path.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(source_path_resolved, canonical_path)

                backup_source = source_path_resolved.with_name(
                    source_path_resolved.name + ".bak"
                )
                if backup_source.is_file() and not self._is_reparse_point(backup_source):
                    backup_relative = relative_path.parent / f"{_game()['stem']}{extension}.bak"
                    backup_destination = temporary_directory / backup_relative
                    backup_destination.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy2(backup_source, backup_destination)

            os.rename(temporary_directory, destination)
            created_directory = True
            with tempfile.NamedTemporaryFile(
                mode="w",
                encoding="utf-8",
                newline="",
                prefix=f".{profile_id}.",
                suffix=".tmp",
                dir=root,
                delete=False,
            ) as stream:
                metadata_temporary = Path(stream.name)
                json.dump({"id": profile_id, "name": clean_name}, stream, ensure_ascii=False)
                stream.write("\n")
            os.replace(metadata_temporary, root / f"{profile_id}.json")
            metadata_temporary = None
        except Exception:
            if created_directory:
                shutil.rmtree(destination, ignore_errors=True)
            raise
        finally:
            if temporary_directory.exists():
                shutil.rmtree(temporary_directory, ignore_errors=True)
            if metadata_temporary is not None:
                try:
                    metadata_temporary.unlink(missing_ok=True)
                except OSError:
                    pass
        return profile_id

    def _display_create_save_profile_dialog(
        self, profile_directory: Path, mode: str, parent=None
    ) -> str | None:
        if mode not in {self.ProfileIsolated, self.InstanceShared}:
            return None

        dialog = QDialog(parent or self.__parent_widget)
        dialog.setObjectName("EldenRingCreateSaveProfileDialog")
        dialog.setWindowTitle(_tr("Create Elden Ring save profile"))
        dialog.setMinimumSize(700, 460)
        dialog.resize(780, 500)
        dialog.setSizeGripEnabled(True)
        layout = QVBoxLayout(dialog)
        layout.setContentsMargins(16, 16, 16, 12)
        layout.setSpacing(12)

        header = QFrame(dialog)
        header.setObjectName("saveProfileHeader")
        header_layout = QVBoxLayout(header)
        header_layout.setContentsMargins(14, 10, 14, 10)
        header_layout.setSpacing(3)
        _add_circular_heading(
            header_layout,
            header,
            _tr("Create a save profile"),
            "saveProfileTitle",
            ":/MO/gui/mainwindow/files/save.svg",
            "saveProfileHeaderIcon",
            30,
            "S",
        )
        intro = QLabel(
            _tr("Start with a fresh save or copy an existing save into a separate profile."),
            header,
        )
        intro.setObjectName("saveProfileSubtitle")
        intro.setWordWrap(True)
        header_layout.addWidget(intro)
        layout.addWidget(header)

        details_group = QFrame(dialog)
        details_group.setObjectName("saveProfileDetailsCard")
        details_layout = QVBoxLayout(details_group)
        details_layout.setContentsMargins(14, 11, 14, 11)
        details_layout.setSpacing(6)
        details_heading = QLabel(_tr("Profile name"), details_group)
        details_heading.setObjectName("saveProfileCardTitle")
        details_layout.addWidget(details_heading)
        name_row = QHBoxLayout()
        name_edit = QLineEdit(details_group)
        name_edit.setObjectName("saveProfileNameEdit")
        name_edit.setAccessibleName(_tr("Save profile name"))
        name_edit.setPlaceholderText(_tr("For example: Modded journey"))
        name_edit.setMaxLength(64)
        name_row.addWidget(name_edit, 1)
        details_layout.addLayout(name_row)
        layout.addWidget(details_group)

        source_group = QFrame(dialog)
        source_group.setObjectName("saveProfileStartingSaveCard")
        source_layout = QVBoxLayout(source_group)
        source_layout.setContentsMargins(14, 11, 14, 11)
        source_layout.setSpacing(7)
        source_heading = QLabel(_tr("Starting save"), source_group)
        source_heading.setObjectName("saveProfileCardTitle")
        source_layout.addWidget(source_heading)
        source_note = QLabel(
            _trs("Choose a new empty save or import an existing one: a vanilla .sl2 or "
            "a Seamless Co-op .co2. Imports are copied as ER0000 with the same "
            "extension, with their .bak when there is one. The source is left "
            "unchanged. Close Elden Ring before importing."),
            source_group,
        )
        source_note.setObjectName("saveProfileSourceNote")
        source_note.setWordWrap(True)
        source_layout.addWidget(source_note)
        source_row = QHBoxLayout()
        source_label = QLabel(_tr("Start from:"), source_group)
        source_combo = QComboBox(source_group)
        source_combo.setObjectName("saveProfileSourceCombo")
        source_combo.addItem(_tr("Start a new game with an empty save profile"), None)
        source_combo.setMaxVisibleItems(10)
        source_combo.setSizeAdjustPolicy(
            QComboBox.SizeAdjustPolicy.AdjustToMinimumContentsLengthWithIcon
        )
        source_combo.setMinimumContentsLength(34)
        source_combo.view().setMinimumWidth(480)
        try:
            sources = self._create_instance_save_sources(self._known_save_suffixes())
        except (OSError, RuntimeError, ValueError):
            sources = []
        for label, source_path, relative_path in sources:
            relative = Path(relative_path)
            if not relative.parts:
                continue
            try:
                source_root = source_path.parents[len(relative.parts) - 1]
            except IndexError:
                continue
            index = source_combo.count()
            source_combo.addItem(label, (str(source_path), str(source_root)))
            source_combo.setItemData(
                index,
                f"{label}\n{source_path}",
                Qt.ItemDataRole.ToolTipRole,
            )
        source_row.addWidget(source_label)
        source_row.addWidget(source_combo, 1)
        source_layout.addLayout(source_row)
        layout.addWidget(source_group)

        location_card = QFrame(dialog)
        location_card.setObjectName("saveProfileLocationCard")
        location_layout = QVBoxLayout(location_card)
        location_layout.setContentsMargins(12, 8, 12, 8)
        location_layout.setSpacing(3)
        location_caption = QLabel(_tr("Save profile folder"), location_card)
        location_caption.setObjectName("saveProfileLocationCaption")
        location_label = QLabel(
            str(self._save_profiles_root_directory(profile_directory, mode)),
            location_card,
        )
        location_label.setObjectName("saveProfileLocationPath")
        location_label.setWordWrap(True)
        location_label.setTextInteractionFlags(
            Qt.TextInteractionFlag.TextSelectableByMouse
        )
        location_layout.addWidget(location_caption)
        location_layout.addWidget(location_label)
        layout.addWidget(location_card)

        status = QLabel(dialog)
        status.setObjectName("saveProfileStatus")
        status.setWordWrap(True)
        layout.addWidget(status)

        buttons = QDialogButtonBox(
            QDialogButtonBox.StandardButton.Save
            | QDialogButtonBox.StandardButton.Cancel,
            parent=dialog,
        )
        buttons.setObjectName("saveProfileButtons")
        create_button = buttons.button(QDialogButtonBox.StandardButton.Save)
        if create_button is not None:
            create_button.setText(_tr("Create save profile"))
            create_button.setObjectName("saveProfileCreateButton")
            create_button.setDefault(True)
        cancel_button = buttons.button(QDialogButtonBox.StandardButton.Cancel)
        if cancel_button is not None:
            cancel_button.setObjectName("saveProfileCancelButton")
            existing_names = {
                existing_name.casefold()
                for _profile_id, existing_name in self._read_named_save_profiles(
                    profile_directory, mode
                )
            }

            def update_create_button(name: str) -> None:
                try:
                    clean_name = self._validated_save_profile_name(name)
                except ValueError:
                    create_button.setEnabled(False)
                    status.clear()
                    return
                duplicate = clean_name.casefold() in existing_names
                create_button.setEnabled(not duplicate)
                status.setText(
                    _tr("A save profile with this name already exists here.")
                    if duplicate
                    else ""
                )

            name_edit.textChanged.connect(update_create_button)
            update_create_button(name_edit.text())
        layout.addWidget(buttons)

        def create_profile() -> None:
            selected_source = source_combo.currentData()
            # a route's save read during a launch could be the wrong one
            busy_reason = self._transfer_blocked_reason() if selected_source else ""
            if busy_reason:
                self._show_notice(dialog, _tr("Close the game first"), busy_reason, "warning")
                return
            try:
                clean_name = self._validated_save_profile_name(name_edit.text())
                source_path = Path(selected_source[0]) if selected_source else None
                source_root = Path(selected_source[1]) if selected_source else None
                profile_id = self._create_named_save_profile(
                    profile_directory,
                    mode,
                    clean_name,
                    source_path,
                    source_root,
                )
            except (OSError, UnicodeError, ValueError, configparser.Error) as error:
                status.setText(str(error))
                self._show_notice(
                    dialog, _tr("Could not create save profile"), str(error), "warning"
                )
                return
            dialog.setProperty("_eldenRingCreatedSaveProfileId", profile_id)
            dialog.accept()

        buttons.accepted.connect(create_profile)
        buttons.rejected.connect(dialog.reject)
        dialog.exec()
        if dialog.result() != QDialog.DialogCode.Accepted:
            return None
        return str(dialog.property("_eldenRingCreatedSaveProfileId") or "") or None

    # ------------------------------------------------------------------
    # Save formats and launch methods (shown in the Saves dialog)

    def _read_executables(self) -> list[tuple[str, str]]:
        """(title, binary) of the instance's executables, from its
        ModOrganizer.ini (MO2 offers plugins no list of them)."""
        base = self._instance_base()
        if base is None:
            return []
        ini = base / "ModOrganizer.ini"
        if not ini.is_file():
            return []
        settings = QSettings(str(ini), QSettings.Format.IniFormat)
        executables = []
        size = settings.beginReadArray("customExecutables")
        for index in range(size):
            settings.setArrayIndex(index)
            title = str(settings.value("title", "") or "")
            binary = str(settings.value("binary", "") or "")
            if title and binary:
                executables.append((title, binary))
        settings.endArray()
        return executables

    @staticmethod
    def _is_game_launch_binary(binary: str) -> bool:
        name = Path(binary).name.casefold()
        return name in _GAME_LAUNCHERS or name == _game()["process"]

    def _launch_methods(self) -> dict[str, str]:
        base = self._instance_base()
        if base is None:
            return {}
        try:
            data = json.loads((base / _LAUNCH_METHODS_FILENAME).read_text(encoding="utf-8-sig"))
        except (OSError, UnicodeError, ValueError):
            return {}
        methods = data.get("methods") if isinstance(data, dict) else None
        if not isinstance(methods, dict):
            return {}
        return {str(key): value for key, value in methods.items() if value in {"vfs", "swap"}}

    @staticmethod
    def _automatic_launch_method(binary: str) -> str:
        return "swap" if Path(binary).name.casefold() in _AUTO_SWAP_LAUNCHERS else "vfs"

    def _launch_method_of(self, binary: str, methods: dict[str, str]) -> tuple[str, bool]:
        key = os.path.normcase(os.path.abspath(binary))
        if key in methods:
            return methods[key], True
        return self._automatic_launch_method(binary), False

    def _store_launch_method(self, binary: str, method: str | None) -> None:
        """Keeps a hand-picked method; None (or the automatic one) clears it."""
        base = self._instance_base()
        if base is None:
            raise OSError(_tr("The MO2 instance folder is unknown."))
        methods = self._launch_methods()
        key = os.path.normcase(os.path.abspath(binary))
        if method is None or method == self._automatic_launch_method(binary):
            methods.pop(key, None)
        else:
            methods[key] = method
        self._write_launch_file({"methods": methods})

    def _write_launch_file(self, changes: dict) -> None:
        """Updates the instance's launch file, keeping its other keys."""
        base = self._instance_base()
        if base is None:
            raise OSError(_tr("The MO2 instance folder is unknown."))
        path = base / _LAUNCH_METHODS_FILENAME
        try:
            data = json.loads(path.read_text(encoding="utf-8-sig"))
        except (OSError, UnicodeError, ValueError):
            data = {}
        if not isinstance(data, dict):
            data = {}
        data.update({"version": 1, **changes})
        temporary = path.with_name(f".{path.name}.tmp")
        temporary.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
        os.replace(temporary, path)

    # Reforged's online play keeps its own save in this folder of the route
    # unless the switch shares one save (game_eldenring_mo2.py reads both)
    _ReforgedOnlineSavesFolder = "reforged_online"
    _ReforgedOnlineSavesKey = "reforged_online_saves"

    def _reforged_online_separate(self) -> bool:
        base = self._instance_base()
        if base is None:
            return True
        try:
            data = json.loads((base / _LAUNCH_METHODS_FILENAME).read_text(encoding="utf-8-sig"))
        except (OSError, UnicodeError, ValueError):
            return True
        return not isinstance(data, dict) or data.get(self._ReforgedOnlineSavesKey) != "shared"

    def _game_directory(self) -> Path | None:
        try:
            return Path(self.__organizer.managedGame().dataDirectory().absolutePath())
        except (AttributeError, RuntimeError):
            return None

    @staticmethod
    def _settings_extension(settings_path: Path, key: str) -> str:
        try:
            text = settings_path.read_text(encoding="utf-8-sig", errors="replace")
        except OSError:
            return ""
        for line in text.splitlines():
            name, separator, value = line.partition("=")
            if separator and name.strip().casefold() == key:
                value = value.split(";", 1)[0].strip().strip("\"'").lstrip(".")
                # MO2 Revamped: an extension, nothing else ("**" from a mod's
                # settings broke the save list's glob, "x/../y" made odd paths)
                return value if re.fullmatch(r"[A-Za-z0-9]{1,8}", value) else ""
        return ""

    # The Convergence's Nexus page, as the game plugin knows it
    ConvergenceNexusId = "3419"

    @staticmethod
    def _is_convergence(folder: Path) -> bool:
        """Whether a mod folder is The Convergence, as the game plugin decides
        (environment.py, _active_convergence_root): its me3 profile, or its
        Nexus page in meta.ini. A name with "convergence" in it isn't enough
        (a patch for it isn't Convergence)."""
        if (folder / "convergence.me3").is_file() or (folder / "me3" / "convergence.me3").is_file():
            return True
        meta = configparser.ConfigParser(interpolation=None, strict=False)
        try:
            meta.read(folder / "meta.ini", encoding="utf-8-sig")
        except (OSError, UnicodeError, configparser.Error):
            return False
        general = meta["General"] if meta.has_section("General") else {}
        game = str(general.get("gameName", "")).strip().casefold()
        return (
            str(general.get("modid", "")).strip() == EldenRingMo2SaveIsolation.ConvergenceNexusId
            and game in {"eldenring", "elden ring"}
        )

    @staticmethod
    def _convergence_coop_extension(folder: Path) -> str:
        """The co-op save extension Seamless gets with this Convergence, as the
        game plugin gives it (forced_loads.py, _convergence_coop_extension):
        the save_file_extension of the ersc_settings.ini it ships, unless that
        isn't a short plain word or is another save's (sl2, co2, err, cnv...),
        else cnvco2."""
        # mod: alt-saves' default extension, as the game plugin refuses it
        reserved = {"sl2", "co2", "err", "cnv", "mod", "bak", "ini", "dll", "exe", "txt", "json", "tmp"}
        for settings in (folder / "DLLs" / "ersc_settings.ini", folder / "ersc_settings.ini"):
            if not settings.is_file():
                continue
            value = EldenRingMo2SaveIsolation._settings_extension(settings, "save_file_extension")
            if (value and re.fullmatch(r"[a-z0-9]{2,8}", value.casefold())
                    and value.casefold() not in reserved):
                return value
        return "cnvco2"

    def _active_mod_folders(self) -> list[tuple[str, Path]]:
        try:
            mod_list = self.__organizer.modList()
            folders = []
            for name in mod_list.allModsByProfilePriority():
                if not mod_list.state(name) & mobase.ModState.ACTIVE:
                    continue
                mod = mod_list.getMod(name)
                if mod is not None:
                    folders.append((name, Path(mod.absolutePath())))
            return folders
        except (AttributeError, RuntimeError):
            return []

    def _seamless_mod(self) -> str:
        """The highest-priority active MO2 mod that holds Seamless Co-op's
        DLL."""
        dll_name = "nrsc.dll" if EldenRingMo2SaveIsolation._game_key == "nightreign" else "ersc.dll"
        try:
            mod_list = self.__organizer.modList()
            names = list(mod_list.allModsByProfilePriority())
            for name in reversed(names):
                mod = mod_list.getMod(name)
                if (
                    mod_list.state(name) & mobase.ModState.ACTIVE
                    and mod is not None
                    and (Path(mod.absolutePath()) / "SeamlessCoop" / dll_name).is_file()
                ):
                    return name
        except (AttributeError, RuntimeError):
            pass
        return ""

    def _detect_save_formats(self) -> list[dict]:
        """The save formats this instance can produce: the game's own, Seamless
        Co-op's (from an active mod) and alt-saves' (Convergence's .cnv), each
        with its file extension."""
        formats = [
            {
                "key": "vanilla",
                "name": _tr("Elden Ring"),
                "source": _tr("Standard save"),
                "extension": "sl2",
                "available": True,
            }
        ]
        # Seamless Co-op runs only from its MO2 mod, with the game
        seamless_dll = None
        for mod_name, folder in self._active_mod_folders():
            for dll_name in ("ersc.dll", "nrsc.dll"):
                if (folder / "SeamlessCoop" / dll_name).is_file():
                    seamless_dll = (
                        folder / "SeamlessCoop" / dll_name,
                        _tr("From the mod {mod}").format(mod=mod_name),
                    )
                    break
            if seamless_dll is not None:
                break
        seamless_extension = "co2"
        if seamless_dll is not None:
            settings_name = seamless_dll[0].name.replace(".dll", "_settings.ini")
            seamless_extension = (
                self._settings_extension(seamless_dll[0].with_name(settings_name), "save_file_extension")
                or "co2"
            )
        formats.append(
            {
                "key": "seamless",
                "name": "Seamless Co-op",
                "source": seamless_dll[1] if seamless_dll else _tr("Not installed"),
                "extension": seamless_extension,
                "available": seamless_dll is not None,
            }
        )
        # The Convergence with Seamless Co-op: the game plugin gives Seamless
        # Convergence's co-op extension (cnvco2, its DLLs/ersc_settings.ini)
        if seamless_dll is not None and self._game_key == "eldenring":
            for mod_name, folder in self._active_mod_folders():
                if not self._is_convergence(folder):
                    continue
                extension = self._convergence_coop_extension(folder)
                if extension.casefold() == seamless_extension.casefold():
                    break
                formats.append(
                    {
                        "key": "convergence_seamless",
                        "name": _tr("Convergence with Seamless Co-op"),
                        "source": _tr("From the mod {mod}").format(mod=mod_name),
                        "extension": extension,
                        "available": True,
                    }
                )
                break
        alt_saves = None
        for mod_name, folder in self._active_mod_folders():
            candidates = [folder / "altsaves.toml"]
            try:
                candidates += [child / "altsaves.toml" for child in folder.iterdir() if child.is_dir()]
            except OSError:
                pass
            for candidate in candidates:
                if candidate.is_file():
                    alt_saves = (mod_name, self._settings_extension(candidate, "extension") or "mod")
                    break
            if alt_saves is not None:
                break
        if alt_saves is not None:
            convergence = alt_saves[1] == "cnv" or "convergence" in alt_saves[0].casefold()
            formats.append(
                {
                    "key": "alt_saves",
                    "name": "Convergence" if convergence else "alt-saves",
                    "source": _tr("From the mod {mod}").format(mod=alt_saves[0]),
                    "extension": alt_saves[1],
                    "available": True,
                }
            )
        elif self._game_key == "eldenring":
            # mods of Elden Ring only: Nightreign lists them when one is active
            for name, extension in (("Convergence", "cnv"), ("alt-saves", "mod")):
                formats.append(
                    {
                        "key": f"alt_saves_{extension}",
                        "name": name,
                        "source": _tr("Mod not active"),
                        "extension": extension,
                        "available": False,
                    }
                )
        if self._game_key == "eldenring":
            # ELDEN RING Reforged: the bridge names its saves ER0000.err, as
            # its own me3 launch does (Seamless Co-op's extension wins)
            reforged_mod = next(
                (
                    mod_name
                    for mod_name, folder in self._active_mod_folders()
                    if (folder / "DLLs" / "reforged.dll").is_file()
                ),
                None,
            )
            formats.append(
                {
                    "key": "reforged",
                    "name": "ELDEN RING Reforged",
                    "source": (
                        _tr("From the mod {mod}").format(mod=reforged_mod)
                        if reforged_mod
                        else _tr("Mod not active")
                    ),
                    "extension": "err",
                    "available": reforged_mod is not None,
                }
            )
        return formats

    @staticmethod
    def _route_save_time(route: Path, extension: str) -> float | None:
        """When the route's newest save of one format was written, or None."""
        stem = _game()["stem"]
        candidates = [route / f"{stem}.{extension}"]
        try:
            candidates += [
                child / f"{stem}.{extension}"
                for child in route.iterdir()
                if child.is_dir() and child.name != EldenRingMo2SaveIsolation.SaveProfilesDirectoryName
            ]
        except OSError:
            pass
        newest = None
        for candidate in candidates:
            try:
                if candidate.is_file():
                    written = candidate.stat().st_mtime
                    newest = written if newest is None else max(newest, written)
            except OSError:
                continue
        return newest

    @staticmethod
    def _when_text(timestamp: float) -> str:
        moment = datetime.fromtimestamp(timestamp)
        if moment.date() == datetime.now().date():
            return _tr("Today, {time}").format(time=moment.strftime("%H:%M"))
        return moment.strftime("%Y-%m-%d %H:%M")

    def _rename_named_save_profile(
        self, profile_directory: Path, mode: str, profile_id: str, new_name: str
    ) -> None:
        clean_name = self._validated_save_profile_name(new_name)
        root = self._save_profiles_root_directory(profile_directory, mode)
        if root is None:
            raise ValueError(_tr("Named save profiles are unavailable in global Steam mode."))
        for other_id, other_name in self._read_named_save_profiles(profile_directory, mode):
            if other_id != profile_id and other_name.casefold() == clean_name.casefold():
                raise ValueError(_tr("A game save profile with this name already exists."))
        metadata_path = root / f"{profile_id}.json"
        temporary = metadata_path.with_name(f".{metadata_path.name}.tmp")
        temporary.write_text(
            json.dumps({"id": profile_id, "name": clean_name}, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8",
        )
        os.replace(temporary, metadata_path)

    def _delete_named_save_profile(self, profile_directory: Path, mode: str, profile_id: str) -> Path:
        """Moves a named save profile (folder and record) aside, to
        '<save_profiles> Backups/deleted', rather than erasing its saves."""
        root = self._save_profiles_root_directory(profile_directory, mode)
        if root is None or not self._valid_save_profile_id(profile_id):
            raise ValueError(_tr("The selected named save profile is invalid."))
        stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
        target = root.parent / f"{root.name} Backups" / "deleted" / f"{profile_id}-{stamp}"
        target.mkdir(parents=True, exist_ok=False)
        folder = root / profile_id
        if folder.is_dir():
            os.replace(folder, target / profile_id)
        metadata = root / f"{profile_id}.json"
        if metadata.is_file():
            os.replace(metadata, target / metadata.name)
        return target

    # ------------------------------------------------------------------

    def display(self) -> None:
        if not self._active_instance_is_elden_ring():
            return

        profile = self.__organizer.profile()
        if profile is None:
            self._show_notice(
                self.__parent_widget,
                _tr("No active Elden Ring profile"),
                _tr("Select an Elden Ring profile in MO2 before changing save options."),
                "warning",
            )
            return

        # Laid out like MO2's own Settings and Executables windows: pages on
        # the left, cards of setting rows on the right; the theme's global
        # Fluent rules (fluentNav, fluentCard, fluentSettingRow, fluentSwitch)
        # style it, so it follows every Revamped theme.
        # a route to or from the global Steam save: MO2 reloads the profile
        # once the window closes; also one saved earlier that could not be
        # applied yet (MO2's profile-specific saves still say otherwise)
        try:
            stored_mode = self._read_mode(profile)
            local_saves = bool(profile.localSavesEnabled())
            stale_route = (stored_mode == self.GlobalShared) == local_saves
        except Exception:
            stale_route = False
        reload_on_close = {"needed": stale_route}
        dialog = QDialog(self.__parent_widget)
        dialog.setObjectName("EldenRingSaveIsolationDialog")
        dialog.setWindowTitle(_tr("Elden Ring save isolation"))
        dialog.setMinimumSize(900, 600)
        dialog.resize(1000, 680)
        dialog.setSizeGripEnabled(True)
        # no right margin: the pages scroll right at the window's edge, as in
        # Windows 11, and keep their gap from it inside the scroll area
        root = QVBoxLayout(dialog)
        root.setContentsMargins(16, 16, 0, 12)
        root.setSpacing(12)

        body = QHBoxLayout()
        body.setSpacing(16)
        nav = QListWidget(dialog)
        nav.setObjectName("fluentNav")
        nav.setItemDelegate(_NavigationDelegate(nav))
        nav.setFrameShape(QFrame.Shape.NoFrame)
        nav.setMouseTracking(True)
        nav.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        nav.setFixedWidth(232)
        nav.setAccessibleName(_tr("Pages"))
        body.addWidget(nav)

        page_column = QVBoxLayout()
        page_column.setSpacing(4)
        page_column.setContentsMargins(0, 0, 0, 0)
        page_title = QLabel(dialog)
        page_title.setObjectName("saveIsolationPageTitle")
        page_subtitle = QLabel(dialog)
        page_subtitle.setObjectName("saveIsolationPageSubtitle")
        page_subtitle.setWordWrap(True)
        # room for two lines on every page: the cards below don't jump between them
        page_subtitle.setMinimumHeight(2 * page_subtitle.fontMetrics().lineSpacing())
        # one line sits right under the title, as the first of two does
        page_subtitle.setAlignment(Qt.AlignmentFlag.AlignTop | Qt.AlignmentFlag.AlignLeft)
        # the root has no right margin (the pages scroll at the window's
        # edge), so the header keeps the cards' gap itself
        page_title.setContentsMargins(0, 0, 16, 0)
        page_subtitle.setContentsMargins(0, 0, 16, 0)
        page_column.addWidget(page_title)
        page_column.addWidget(page_subtitle)
        page_column.addSpacing(8)
        pages = QStackedWidget(dialog)
        page_column.addWidget(pages, 1)
        body.addLayout(page_column, 1)
        root.addLayout(body, 1)

        footer = QHBoxLayout()
        footer.setSpacing(8)
        footer.setContentsMargins(0, 0, 16, 0)
        help_button = QToolButton(dialog)
        help_button.setObjectName("instanceHelpButton")
        help_button.setText(_tr("How do saves work here?"))
        help_button.setIcon(_glyph_icon(0xE897, muted=True))
        help_button.setToolButtonStyle(Qt.ToolButtonStyle.ToolButtonTextBesideIcon)
        help_button.setAutoRaise(True)
        help_button.setCursor(Qt.CursorShape.PointingHandCursor)
        footer.addWidget(help_button)
        footer.addStretch(1)
        button_box = QDialogButtonBox(QDialogButtonBox.StandardButton.Close, dialog)
        button_box.setObjectName("saveIsolationDialogButtons")
        footer.addWidget(button_box)
        root.addLayout(footer)

        page_texts: list[tuple[str, str]] = []

        def add_page(glyph: int, name: str, subtitle: str) -> QVBoxLayout:
            scroll = QScrollArea(pages)
            scroll.setObjectName("instanceDetailsScroll")
            scroll.setFrameShape(QFrame.Shape.NoFrame)
            scroll.setWidgetResizable(True)
            scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
            content = QWidget(scroll)
            content.setObjectName("fluentPageContent")
            content_layout = QVBoxLayout(content)
            # the gap to the window's edge, with the scroll bar inside it
            content_layout.setContentsMargins(0, 0, 16, 0)
            content_layout.setSpacing(12)
            scroll.setWidget(content)
            # the scroll bar takes its width from the gap: the cards and their
            # switches end at one place on every page, with a bar or without
            scroll.verticalScrollBar().rangeChanged.connect(
                lambda _low, high, layout=content_layout, area=scroll: layout.setContentsMargins(
                    0, 0, 16 - area.verticalScrollBar().sizeHint().width() if high > 0 else 16, 0
                )
            )
            pages.addWidget(scroll)
            item = QListWidgetItem(name, nav)
            item.setData(Qt.ItemDataRole.UserRole, chr(glyph))
            page_texts.append((name, subtitle))
            return content_layout

        def add_card(page: QVBoxLayout, title: str) -> QFrame:
            card = QFrame()
            card.setProperty("fluentCard", True)
            card_layout = QVBoxLayout(card)
            card_layout.setContentsMargins(0, 10, 0, 0)
            card_layout.setSpacing(0)
            heading = QLabel(title, card)
            heading.setObjectName("fluentCardTitle")
            heading.setContentsMargins(18, 0, 18, 8)
            card_layout.addWidget(heading)
            page.addWidget(card)
            return card

        def add_row(card: QFrame, glyph: int, title: str, description: str = "",
                    widgets: tuple = ()) -> tuple[QFrame, QLabel, QLabel]:
            row = QFrame(card)
            row.setObjectName("fluentSettingRow")
            row.setMinimumHeight(62)
            row_layout = QHBoxLayout(row)
            row_layout.setContentsMargins(18, 8, 12, 8)
            row_layout.setSpacing(14)
            row_layout.addWidget(_glyph_label(glyph, row))
            texts = QVBoxLayout()
            texts.setSpacing(2)
            title_label = QLabel(title, row)
            title_label.setObjectName("fluentSettingTitle")
            description_label = QLabel(description, row)
            description_label.setObjectName("fluentSettingDescription")
            description_label.setWordWrap(True)
            description_label.setVisible(bool(description))
            # the row's spare height goes around the text, not between its
            # lines: title and description are as close on every row
            texts.addStretch(1)
            texts.addWidget(title_label)
            texts.addWidget(description_label)
            texts.addStretch(1)
            row_layout.addLayout(texts, 1)
            for widget in widgets:
                widget.setParent(row)
                if isinstance(widget, QCheckBox):
                    _make_switch(widget, title, description)
                    row_layout.addWidget(widget, 0, Qt.AlignmentFlag.AlignVCenter | Qt.AlignmentFlag.AlignRight)
                else:
                    if isinstance(widget, QComboBox):
                        widget.setFixedWidth(300)
                    row_layout.addWidget(widget, 0, Qt.AlignmentFlag.AlignVCenter)
                widget.show()
            card.layout().addWidget(row)
            return row, title_label, description_label

        def clear_rows(card: QFrame) -> None:
            # keeps the card's heading, drops its rows
            layout = card.layout()
            while layout.count() > 1:
                item = layout.takeAt(1)
                if item.widget() is not None:
                    # out of the layout it would still paint until deleted
                    item.widget().hide()
                    item.widget().deleteLater()

        def icon_button(glyph: int, tip: str) -> QToolButton:
            button = QToolButton()
            button.setObjectName("instanceIconButton")
            button.setIcon(_glyph_icon(glyph))
            button.setAutoRaise(True)
            button.setToolTip(tip)
            button.setAccessibleName(tip)
            button.setCursor(Qt.CursorShape.PointingHandCursor)
            return button

        # --- Location ------------------------------------------------------
        location_page = add_page(
            0xE8B7, _tr("Location"),
            _tr("Where this MO2 profile keeps its saves, apart from Steam's."),
        )
        route_card = add_card(location_page, _tr("Save route"))
        mode_box = QComboBox()
        mode_box.setObjectName("saveIsolationModeCombo")
        mode_box.addItem(_tr("Only this profile (recommended)"), self.ProfileIsolated)
        mode_box.addItem(_tr("Shared by this instance's profiles"), self.InstanceShared)
        mode_box.addItem(_tr("Steam's saves (not isolated)"), self.GlobalShared)
        mode_box.setCurrentIndex(max(0, mode_box.findData(self._read_mode(profile))))
        # the room of the save profile row's button, so both lists line up
        mode_spacer = QWidget()
        mode_spacer.setFixedSize(32, 30)
        mode_spacer.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground)
        mode_spacer.setStyleSheet("background: transparent; border: none;")
        _row, _title, mode_description = add_row(
            route_card, 0xE8B7, _tr("Keep saves for"), "", (mode_box, mode_spacer)
        )
        save_profile_combo = QComboBox()
        save_profile_combo.setObjectName("saveIsolationGameProfileCombo")
        save_profile_combo.setMaxVisibleItems(10)
        save_profile_menu_button = icon_button(0xE712, _tr("Save profile actions"))
        save_profile_menu_button.setPopupMode(QToolButton.ToolButtonPopupMode.InstantPopup)
        # a "more" button: the glyph says it opens a menu, no arrow beside it
        save_profile_menu_button.setStyleSheet("QToolButton::menu-indicator { image: none; width: 0px; }")
        save_profile_menu = QMenu(save_profile_menu_button)
        new_action = save_profile_menu.addAction(_tr("New save profile…"))
        rename_action = save_profile_menu.addAction(_tr("Rename…"))
        delete_action = save_profile_menu.addAction(_tr("Delete…"))
        save_profile_menu_button.setMenu(save_profile_menu)
        save_profile_row, _title, save_profile_note = add_row(
            route_card, 0xE74E, _tr("Save profile"),
            _tr("Separate playthroughs inside this MO2 profile."),
            (save_profile_combo, save_profile_menu_button),
        )
        open_route_button = icon_button(0xE838, _tr("Open the folder"))
        _row, _title, route_path_label = add_row(
            route_card, 0xE838, _tr("Folder"), "", (open_route_button,)
        )
        route_path_label.setTextInteractionFlags(Qt.TextInteractionFlag.TextSelectableByMouse)

        state_card = add_card(location_page, _tr("Right now"))
        open_steam_button = icon_button(0xE838, _tr("Open Steam's save folder"))
        _row, _title, steam_state_label = add_row(
            state_card, 0xE753, _tr("Steam's saves"), "", (open_steam_button,)
        )
        files_card = add_card(location_page, _tr("Save files in this route"))
        status_label = QLabel(dialog)
        status_label.setObjectName("fluentSettingDescription")
        status_label.setWordWrap(True)
        status_label.setContentsMargins(4, 0, 4, 0)
        location_page.addWidget(status_label)
        location_page.addStretch(1)

        # --- Programs ------------------------------------------------------
        programs_page = add_page(
            0xE756, _tr("Programs"),
            _tr("ELDEN RING Reforged's online launcher does not work inside MO2's virtual "
            "folder (VFS). MO2 starts it outside and puts this profile's saves in place "
            "for the run, then collects them when the game closes.")
            if self._game_key == "eldenring"
            else _tr("Some launchers don't work inside MO2's virtual folder (VFS). MO2 starts "
            "them outside and puts this profile's saves in place for the run, then "
            "collects them when the game closes."),
        )
        programs_card = add_card(programs_page, _tr("Launchers"))
        programs_page.addStretch(1)

        # --- Backups -------------------------------------------------------
        backups_page = add_page(
            0xEA35, _tr("Backups"),
            _tr("MO2 copies this route's saves before every launch."),
        )
        backups_card = add_card(backups_page, _tr("Latest backups"))
        tools_card = add_card(backups_page, _tr("Tools"))
        transfer_button = QPushButton(_tr("Transfer…"))
        transfer_button.setMinimumWidth(_ROW_BUTTON_WIDTH)
        add_row(
            tools_card, 0xE8AB, _tr("Transfer a save"),
            _tr("Copy one save between this profile, the shared route and Steam's folder."),
            (transfer_button,),
        )
        all_backups_button = QPushButton(_tr("Open…"))
        all_backups_button.setMinimumWidth(_ROW_BUTTON_WIDTH)
        add_row(
            tools_card, 0xEA35, _tr("All backups"),
            _tr("Browse every backup of a route and restore one."),
            (all_backups_button,),
        )
        export_button = QPushButton(_tr("Export…"))
        export_button.setMinimumWidth(_ROW_BUTTON_WIDTH)
        add_row(
            tools_card, 0xEDE1, _tr("Export all my saves"),
            _tr("Copies the saves of every route to a folder you choose, for example "
            "before reinstalling Windows."),
            (export_button,),
        )
        copy_report_button = QPushButton(_tr("Copy"))
        copy_report_button.setMinimumWidth(_ROW_BUTTON_WIDTH)
        add_row(
            tools_card, 0xE9D9, _tr("Diagnostics"),
            _tr("Copies the routes and settings for a bug report."),
            (copy_report_button,),
        )
        backups_page.addStretch(1)

        def show_page(index: int) -> None:
            if 0 <= index < len(page_texts):
                pages.setCurrentIndex(index)
                page_title.setText(page_texts[index][0])
                page_subtitle.setText(page_texts[index][1])

        nav.currentRowChanged.connect(show_page)
        # accessibility tools select a page without moving the current row
        nav.itemSelectionChanged.connect(
            lambda: show_page(nav.row(nav.selectedItems()[0])) if nav.selectedItems() else None
        )

        def selected_route() -> Path:
            return self._save_directory_for_selection(
                self._profile_directory(profile),
                mode_box.currentData(),
                str(save_profile_combo.currentData() or ""),
            )

        def save_state(route: Path, extension: str) -> str:
            written = self._route_save_time(route, extension)
            if written is None:
                return _tr("no save yet")
            if datetime.fromtimestamp(written).date() == datetime.now().date():
                return _tr("last saved today at {time}").format(
                    time=datetime.fromtimestamp(written).strftime("%H:%M")
                )
            return _tr("last saved {when}").format(when=self._when_text(written))

        def refresh_files(route: Path) -> None:
            clear_rows(files_card)
            for save_format in self._detect_save_formats():
                file_name = f"{_game()['stem']}.{save_format['extension']}"
                # with its mod off, a save this route already has is still listed
                if not save_format["available"] and not (
                    (route / file_name).is_file() or any(route.glob(f"*/{file_name}"))
                ):
                    continue
                state = save_state(route, save_format["extension"])
                add_row(
                    files_card, 0xE74E, save_format["name"],
                    f"{file_name} · {state} · {save_format['source']}",
                )
                if (
                    save_format["key"] == "reforged"
                    and mode_box.currentData() != self.GlobalShared
                    and self._reforged_online_separate()
                ):
                    # online play's own save, kept apart from the offline one
                    online_state = save_state(
                        route / self._ReforgedOnlineSavesFolder, save_format["extension"]
                    )
                    add_row(
                        files_card, 0xE774, _tr("ELDEN RING Reforged (online)"),
                        f"{file_name} · {online_state} · "
                        + _tr("Its own save, in the folder {folder} of this route").format(
                            folder=self._ReforgedOnlineSavesFolder
                        ),
                    )

        def add_reforged_online_row(title: str) -> None:
            global_route = mode_box.currentData() == self.GlobalShared
            separate = self._reforged_online_separate()
            if global_route:
                reason = _tr("Starts outside the VFS, as its online mode needs. With the global "
                             "Steam save, online and offline play share it; a profile or "
                             "instance route can keep them apart.")
            elif separate:
                reason = _tr("Starts outside the VFS, as its online mode needs. Online play keeps "
                             "its own save, apart from the offline one you play with other MO2 "
                             "mods; the first time it starts from a copy of the offline save.")
            else:
                reason = _tr("Starts outside the VFS, as its online mode needs. Online and "
                             "offline play share this profile's save.")
            switch = QCheckBox()
            switch.setAccessibleName(_tr("Separate online saves"))
            switch.setToolTip(_tr("Separate online saves"))
            switch.setChecked(separate and not global_route)
            switch.setEnabled(not global_route)
            add_row(programs_card, 0xE774, title, reason, (switch,))

            def toggled(on: bool) -> None:
                try:
                    self._write_launch_file(
                        {self._ReforgedOnlineSavesKey: "separate" if on else "shared"}
                    )
                except OSError as error:
                    self._show_notice(dialog, _tr("Could not save"), str(error), "warning")
                qInfo(
                    "Elden Ring MO2 Save Isolation: Reforged online now "
                    f"{'keeps its own save' if on else 'shares the offline save'}."
                )
                QTimer.singleShot(0, refresh_programs)
                QTimer.singleShot(0, lambda: refresh_files(selected_route()))

            switch.toggled.connect(toggled)

        def refresh_programs() -> None:
            clear_rows(programs_card)
            methods = self._launch_methods()
            shown = 0
            for title, binary in self._read_executables():
                binary_name = Path(binary).name.casefold()
                # the game itself always runs inside the VFS, with every mod
                # (Seamless Co-op's included): it has no choice to show
                if not self._is_game_launch_binary(binary) or binary_name == _game()["process"]:
                    continue
                shown += 1
                if binary_name == "reforgedlauncher.exe":
                    # always outside the VFS; its switch keeps online play on
                    # a save of its own
                    add_reforged_online_row(title)
                    continue
                method, by_hand = self._launch_method_of(binary, methods)
                reason = _tr("Outside the VFS, MO2's mods and native DLLs are not loaded.")
                reason += " " + (_tr("Chosen by hand.") if by_hand else _tr("Set automatically."))
                switch = QCheckBox()
                switch.setChecked(method == "swap")
                add_row(programs_card, 0xE756, title, reason, (switch,))

                def toggled(on: bool, path: str = binary, name: str = title) -> None:
                    try:
                        self._store_launch_method(path, "swap" if on else "vfs")
                    except OSError as error:
                        self._show_notice(dialog, _tr("Could not save"), str(error), "warning")
                    qInfo(
                        f"Elden Ring MO2 Save Isolation: '{name}' now starts "
                        f"{'outside the VFS' if on else 'inside the VFS'}."
                    )
                    QTimer.singleShot(0, refresh_programs)

                switch.toggled.connect(toggled)
            if not shown:
                add_row(
                    programs_card, 0xE946, _tr("No launcher needs it"),
                    _tr("The game starts inside the VFS with every MO2 mod.")
                    if _game()["process"] != "eldenring.exe"
                    else _tr("The game starts inside the VFS with every MO2 mod. Install ELDEN RING "
                             "Reforged with its online mode and its launcher appears here."),
                )

        def refresh_backups(route: Path) -> None:
            clear_rows(backups_card)
            base = self._instance_base()
            backups = []
            if base is not None:
                backup_root = self._auto_backup_root(route, base, mode_box.currentData() == self.GlobalShared)
                try:
                    # a copy still being made (or cut short) is a hidden
                    # ".<name>.copying" folder: as in the backups window, not one
                    backups = sorted(
                        (
                            entry
                            for entry in backup_root.iterdir()
                            if entry.is_dir() and not entry.name.startswith(".")
                        ),
                        key=self._backup_age_key,
                        reverse=True,
                    )[:5]
                except OSError:
                    backups = []
            for backup in backups:
                try:
                    when = self._when_text(backup.stat().st_mtime)
                    count = sum(1 for file in backup.rglob("*") if file.is_file())
                except OSError:
                    when, count = backup.name, 0
                restore = QPushButton(_tr("Restore…"))
                restore.setMinimumWidth(_ROW_BUTTON_WIDTH)
                restore.clicked.connect(
                    lambda _checked=False, chosen=backup: (
                        self._display_restore_dialog(
                            self._profile_directory(profile), dialog, selected_route(), chosen
                        ),
                        # this row is rebuilt: not from inside its own click
                        QTimer.singleShot(0, refresh_details),
                    )
                )
                add_row(
                    backups_card, 0xE81C, when,
                    _tr("1 file") if count == 1 else _tr("{count} files").format(count=count),
                    (restore,),
                )
            if not backups:
                add_row(backups_card, 0xE946, _tr("No backups yet"),
                        _tr("The first one is made when you launch the game."))

        def refresh_details() -> None:
            mode = mode_box.currentData()
            profile_directory = self._profile_directory(profile)
            route_key = f"{self._normalized_path(profile_directory)}|{mode}"
            if dialog.property("_eldenRingSaveUiSaveProfileRouteKey") != route_key:
                selected_id = self._read_save_profile_id_directory(profile_directory, mode)
                self._populate_save_profile_combo(
                    save_profile_combo, profile_directory, mode, selected_id
                )
                dialog.setProperty("_eldenRingSaveUiSaveProfileRouteKey", route_key)

            selected_save_id = str(save_profile_combo.currentData() or "")
            selected_save_name = save_profile_combo.currentText()
            save_profile_combo.setProperty(
                "_eldenRingMissingSaveProfile",
                self._is_missing_save_profile_selection(save_profile_combo, selected_save_id),
            )
            local_saves_on = bool(profile.localSavesEnabled())
            active_path = self._save_directory_for_selection(profile_directory, mode, selected_save_id)
            named_available = mode in {self.ProfileIsolated, self.InstanceShared}
            mode_description.setText(self.mode_description(mode))
            mode_description.setVisible(True)
            save_profile_row.setEnabled(named_available)
            rename_action.setEnabled(named_available and bool(selected_save_id))
            delete_action.setEnabled(named_available and bool(selected_save_id))
            route_path_label.setText(str(active_path))
            route_path_label.setVisible(True)

            pending = EldenRingMo2SaveDiagnose._pending_sessions()
            running = _running_process_names()
            if running is not None and _game()["process"] in running:
                steam_state = (
                    _tr("In use by the running game.")
                    if mode == self.GlobalShared
                    else _tr("Set aside while the game runs; they come back when it closes.")
                )
            elif pending:
                steam_state = _tr("Still set aside by an earlier launch: MO2 puts them back "
                                  "once the game is closed.")
            else:
                steam_state = _tr("In their folder, untouched.")
            steam_state_label.setText(steam_state)
            steam_state_label.setVisible(True)

            if save_profile_combo.property("_eldenRingMissingSaveProfile"):
                status_label.setText(
                    _tr("<b>Save profile unavailable.</b> Choose an available profile "
                    "or the standard saves before saving.")
                )
            elif (mode in {self.ProfileIsolated, self.InstanceShared} and not local_saves_on) or (
                mode == self.GlobalShared and local_saves_on
            ):
                status_label.setText(
                    _tr("<b>Route saved.</b> MO2 applies it when you close this "
                    "window, without restarting.")
                )
            else:
                status_label.setText("")

            refresh_files(active_path)
            refresh_programs()
            refresh_backups(active_path)
            qInfo(
                "Elden Ring MO2 Save Isolation: route shown for "
                f"'{profile.name()}': {mode}, save profile '{selected_save_name}'."
            )

        def open_folder(path: Path) -> None:
            if not path.is_dir():
                self._show_notice(
                    dialog,
                    _tr("Save folder not found"),
                    _tr("This folder does not exist yet:\n\n{path}").format(path=path),
                    "info",
                )
                return
            QDesktopServices.openUrl(QUrl.fromLocalFile(str(path)))

        def copy_diagnostics() -> None:
            selected_mode = mode_box.currentData()
            selected_path = self._active_save_directory(profile, selected_mode)
            saved_mode = self._read_mode(profile)
            methods = self._launch_methods()
            lines = [
                "Elden Ring MO2 save-routing diagnostics",
                f"Profile: {profile.name()}",
                f"Profile path: {self._profile_directory(profile)}",
                f"Saved mode: {saved_mode}",
                f"Selected mode: {selected_mode}",
                "MO2 profile-specific saves: "
                + ("enabled" if bool(profile.localSavesEnabled()) else "disabled"),
                f"Selected save folder: {selected_path}",
                f"Profile save folder: {self._profile_save_directory(profile)}",
                f"Instance-shared folder: {self._instance_shared_directory(profile)}",
                f"Global save folder: {self._global_save_directory()}",
            ]
            for save_format in self._detect_save_formats():
                lines.append(
                    f"Format {save_format['name']}: .{save_format['extension']} "
                    f"({'available' if save_format['available'] else 'not in use'})"
                )
            for title, binary in self._read_executables():
                if self._is_game_launch_binary(binary):
                    method, by_hand = self._launch_method_of(binary, methods)
                    lines.append(
                        f"Program {title}: {method} ({'by hand' if by_hand else 'automatic'})"
                    )
            QApplication.clipboard().setText("\n".join(lines))
            self._show_notice(
                dialog,
                _tr("Diagnostics copied"),
                _tr("Save-routing information was copied to the clipboard. It includes "
                "local paths and may include your Windows user name; review it "
                "before sharing."),
                "success",
            )

        def show_help() -> None:
            self._show_notice(
                dialog,
                _tr("How do saves work here?"),
                _tr("Each MO2 profile can keep its own saves, so modded play never "
                "touches your Steam character. While the game runs, Steam's save "
                "folder is set aside; it comes back unchanged when the game closes.\n\n"
                "Mods with their own save file (Seamless Co-op's .co2, Convergence's "
                ".cnv) keep it next to the normal one, in the same route.\n\n"
                "Launchers that fail inside MO2's virtual folder start outside it: MO2 "
                "puts the route's saves in Steam's folder for the run and takes them "
                "back afterwards. A backup of the route is made before every launch.")
                if self._game_key == "eldenring"
                else _tr("Each MO2 profile can keep its own saves, so modded play never "
                "touches your Steam character. While the game runs, Steam's save "
                "folder is set aside; it comes back unchanged when the game closes.\n\n"
                "Mods with their own save file (Seamless Co-op's .co2) keep it next to "
                "the normal one, in the same route.\n\n"
                "Launchers that fail inside MO2's virtual folder start outside it: MO2 "
                "puts the route's saves in Steam's folder for the run and takes them "
                "back afterwards. A backup of the route is made before every launch."),
                "help",
            )

        def save_profiles_busy() -> bool:
            # a launch outside the VFS writes back to its folder when the game
            # closes, which would bring a deleted one back with no record
            if not self._transfer_blocked_reason():
                return False
            self._show_notice(
                dialog,
                _tr("Close the game first"),
                _tr("Save profiles can't change while the game runs or Steam's saves are "
                "still set aside. Close it and try again."),
                "warning",
            )
            return True

        def create_save_profile() -> None:
            mode = mode_box.currentData()
            if mode == self.GlobalShared or save_profiles_busy():
                return
            profile_id = self._display_create_save_profile_dialog(
                self._profile_directory(profile), mode, dialog
            )
            if profile_id is None:
                return
            self._populate_save_profile_combo(
                save_profile_combo, self._profile_directory(profile), mode, profile_id
            )
            dialog.setProperty(
                "_eldenRingSaveUiSaveProfileRouteKey",
                f"{self._normalized_path(self._profile_directory(profile))}|{mode}",
            )
            persist_route_selection()

        def rename_save_profile() -> None:
            mode = mode_box.currentData()
            profile_id = str(save_profile_combo.currentData() or "")
            if not profile_id:
                return
            new_name, accepted = QInputDialog.getText(
                dialog,
                _tr("Rename save profile"),
                _tr("New name:"),
                text=save_profile_combo.currentText(),
            )
            if not accepted:
                return
            try:
                self._rename_named_save_profile(
                    self._profile_directory(profile), mode, profile_id, new_name
                )
            except (OSError, ValueError) as error:
                self._show_notice(dialog, _tr("Could not rename"), str(error), "warning")
                return
            dialog.setProperty("_eldenRingSaveUiSaveProfileRouteKey", "")
            refresh_details()

        def delete_save_profile() -> None:
            mode = mode_box.currentData()
            profile_id = str(save_profile_combo.currentData() or "")
            if not profile_id or save_profiles_busy():
                return
            if not self._ask_confirmation(
                dialog,
                _tr("Delete this save profile?"),
                _tr("{name} is moved, with its saves, to a 'deleted' folder beside the "
                "save profiles; nothing is erased. This MO2 profile goes back to its "
                "standard saves.").format(name=save_profile_combo.currentText())
                + (
                    "\n\n" + _tr("Other MO2 profiles of this instance that use it will have "
                                 "to choose another one before launching the game.")
                    if mode == self.InstanceShared
                    else ""
                ),
                _tr("Delete"),
                _tr("Cancel"),
                "warning",
            ):
                return
            # the game may have been started while the question was open
            if save_profiles_busy():
                return
            try:
                kept = self._delete_named_save_profile(
                    self._profile_directory(profile), mode, profile_id
                )
            except (OSError, ValueError) as error:
                self._show_notice(dialog, _tr("Could not delete"), str(error), "warning")
                return
            qInfo(f"Elden Ring MO2 Save Isolation: save profile {profile_id} moved to '{kept}'.")
            self._show_notice(
                dialog,
                _tr("Save profile deleted"),
                _tr("Its saves are kept in this folder:\n{path}").format(path=kept),
                "info",
            )
            self._populate_save_profile_combo(
                save_profile_combo, self._profile_directory(profile), mode, ""
            )
            persist_route_selection()
            refresh_details()

        def restore_saved_selection() -> None:
            saved_mode = self._read_mode(profile)
            mode_box.blockSignals(True)
            mode_index = mode_box.findData(saved_mode)
            if mode_index >= 0:
                mode_box.setCurrentIndex(mode_index)
            mode_box.blockSignals(False)
            dialog.setProperty("_eldenRingSaveUiSaveProfileRouteKey", "")
            refresh_details()

        def persist_route_selection(*_args) -> None:
            mode = mode_box.currentData()
            selected_save_id = str(save_profile_combo.currentData() or "")
            if (
                mode != self.GlobalShared
                and save_profile_combo.property("_eldenRingMissingSaveProfile")
            ):
                self._show_notice(
                    dialog,
                    _tr("Save profile unavailable"),
                    _tr("Choose an available named save profile before saving."),
                    "warning",
                )
                return
            if mode != self.GlobalShared and selected_save_id:
                available_ids = {
                    profile_id
                    for profile_id, _name in self._read_named_save_profiles(
                        self._profile_directory(profile), mode
                    )
                }
                if selected_save_id not in available_ids:
                    self._show_notice(
                        dialog,
                        _tr("Save profile unavailable"),
                        _tr("Choose an available named save profile before saving."),
                        "warning",
                    )
                    return
            try:
                profile_directory = self._profile_directory(profile)
                previous_mode = self._read_mode(profile)
                previous_save_id = self._read_save_profile_id_directory(profile_directory, mode)
            except Exception:
                qInfo(
                    "Elden Ring MO2 Save Isolation: route state read failed:\n"
                    + traceback.format_exc()
                )
                self._show_notice(
                    dialog,
                    _tr("Could not read route"),
                    _tr("The current save route could not be read. See the MO2 log."),
                    "warning",
                )
                restore_saved_selection()
                return
            if mode == previous_mode and selected_save_id == previous_save_id:
                refresh_details()
                return
            if mode == self.GlobalShared:
                confirmed_global = self._ask_confirmation(
                    dialog,
                    _tr("Use the global Steam save?"),
                    _tr("This shares the same save folder with Steam and all MO2 "
                    "instances that use the global path. Modded play can alter "
                    "the vanilla character.\n\n"
                    "Choose Use global save to store this route for the "
                    "current profile. Closing this prompt or keeping the current "
                    "mode leaves the saved route unchanged."),
                    _tr("Use global save"),
                    _tr("Keep current mode"),
                    "warning",
                    default_accept=False,
                )
                if not confirmed_global:
                    restore_saved_selection()
                    status_label.setText(
                        _tr("<b>Global Steam route not applied.</b> "
                        "The previously saved mode remains active.")
                    )
                    qInfo(
                        "Elden Ring MO2 Save Isolation: global Steam route "
                        f"selection was cancelled for profile '{profile.name()}'; "
                        f"stored mode remains '{self._read_mode(profile)}'."
                    )
                    return
            try:
                self._save_mode(
                    profile,
                    mode,
                    selected_save_id if mode != self.GlobalShared else None,
                )
                persisted_mode = self._read_mode(profile)
                persisted_save_id = self._read_save_profile_id_directory(profile_directory, mode)
                expected_save_id = selected_save_id if mode != self.GlobalShared else ""
                if persisted_mode != mode or persisted_save_id != expected_save_id:
                    raise OSError(
                        _tr("The selected save route could not be verified after writing. "
                        "The menu will return to the route currently stored on disk.")
                    )
            except (OSError, UnicodeError, configparser.Error, ValueError) as error:
                qInfo(
                    "Elden Ring MO2 Save Isolation: could not verify the selected "
                    f"mode '{mode}' for profile '{profile.name()}': {error}"
                )
                self._show_notice(dialog, _tr("Could not save route"), str(error), "warning")
                restore_saved_selection()
                return
            self._discard_pending_mode(profile_directory)
            qInfo(
                "Elden Ring MO2 Save Isolation: saved and verified mode "
                f"'{mode}' for profile '{profile.name()}'; named save profile "
                f"selected: {bool(selected_save_id)}."
            )
            refresh_details()
            restart_required = (previous_mode == self.GlobalShared) != (mode == self.GlobalShared)
            if not restart_required:
                status_label.setText(
                    _tr("<b>Saved for {profile}.</b> The selected local "
                    "save route will be used the next time Elden Ring starts. "
                    "MO2 does not need to restart.").format(profile=profile.name())
                )
                return

            # MO2 reloads the profile once this window closes: the window
            # keeps using this profile object, which a reload replaces
            reload_on_close["needed"] = True
            status_label.setText(
                _tr("<b>Route saved for {profile}.</b> MO2 applies it when you "
                "close this window, without restarting.").format(profile=profile.name())
            )

        def route_selection_changed(*_args) -> None:
            refresh_details()
            persist_route_selection()

        mode_box.currentIndexChanged.connect(route_selection_changed)
        save_profile_combo.currentIndexChanged.connect(route_selection_changed)
        new_action.triggered.connect(create_save_profile)
        rename_action.triggered.connect(rename_save_profile)
        delete_action.triggered.connect(delete_save_profile)
        open_route_button.clicked.connect(lambda: open_folder(selected_route()))
        open_steam_button.clicked.connect(lambda: open_folder(self._global_save_directory()))
        copy_report_button.clicked.connect(copy_diagnostics)
        transfer_button.clicked.connect(
            lambda: (
                self._display_transfer_dialog(self._profile_directory(profile), profile.name(), dialog),
                refresh_details(),
            )
        )
        export_button.clicked.connect(lambda: self._export_all_saves(dialog))
        all_backups_button.clicked.connect(
            lambda: (
                self._display_restore_dialog(self._profile_directory(profile), dialog, selected_route()),
                refresh_details(),
            )
        )
        help_button.clicked.connect(show_help)
        button_box.rejected.connect(dialog.reject)

        refresh_details()
        nav.setCurrentRow(0)
        show_page(0)
        qInfo(
            "Elden Ring MO2 Save Isolation: opened Tools for profile "
            f"'{profile.name()}' with stored mode '{self._read_mode(profile)}'; "
            "named save profile selected: "
            f"{bool(save_profile_combo.currentData())}."
        )
        dialog.exec()
        if reload_on_close["needed"]:
            QTimer.singleShot(0, self._apply_saved_route)

    def _game_or_launcher_running(self) -> bool:
        """Whether the managed game or one of its own launchers runs: not the
        other game, and Easy Anti-Cheat's launcher only from this game's
        folder (as the game plugin's _open_launcher counts it). True too when
        that can't be told."""
        processes = _running_processes()
        if processes is None:
            return True
        game = _game()
        game_directory = None
        for pid, name in processes:
            if name == game["process"]:
                return True
            if name not in game["launchers"]:
                continue
            if name == _ANTI_CHEAT_LAUNCHER:
                image = _process_image_path(pid)
                if image is None:
                    return True
                if game_directory is None:
                    try:
                        # both sides resolved: a game folder reached through a
                        # junction or a short name still matches its launcher
                        game_directory = os.path.normcase(
                            os.path.realpath(self.__organizer.managedGame().gameDirectory().absolutePath())
                        ).rstrip(os.sep)
                    except Exception:  # no game folder known: count it
                        return True
                try:
                    image_path = os.path.normcase(os.path.realpath(image))
                except (OSError, ValueError):
                    return True
                if not image_path.startswith(game_directory + os.sep):
                    continue
            return True
        return False

    def _apply_saved_route(self) -> None:
        """Reloads the current profile in MO2, as switching to another profile
        and back does, so a route to or from the global Steam save applies
        without a restart. An MO2 without that reload offers the restart."""
        main_window = self.__parent_widget
        # while the game or a launcher runs, or Steam saves are still set
        # aside, a route change could put one route's saves in another's
        # place: it waits, and this window applies it once closed again
        # (a process list that can't be read counts as busy, as for copies)
        busy = self._game_or_launcher_running()
        if busy or EldenRingMo2SaveDiagnose._pending_sessions():
            self._show_notice(
                main_window,
                _tr("Route saved"),
                _tr("Close the game and its launcher, then open Tools > Save isolation "
                "and close it again: MO2 applies the save route then."),
                "info",
            )
            return
        try:
            # the slot's own answer: PyQt6 returns None without Q_RETURN_ARG
            reloaded = main_window is not None and QMetaObject.invokeMethod(
                main_window,
                "reloadProfileFromPlugin",
                Qt.ConnectionType.DirectConnection,
                Q_RETURN_ARG(bool),
            ) is True
        except (RuntimeError, TypeError):
            reloaded = False
        if reloaded:
            qInfo("Elden Ring MO2 Save Isolation: MO2 reloaded the profile for the new route.")
            return
        qInfo("Elden Ring MO2 Save Isolation: this MO2 cannot reload the profile; offering a restart.")
        if self._ask_confirmation(
            main_window,
            _tr("Restart MO2 to apply Steam save routing?"),
            _tr("This change switches to or from the global Steam save. Restart "
            "Mod Organizer before launching Elden Ring so it can reload the "
            "profile-specific save setting, or choose Later and restart manually."),
            _tr("Restart now"),
            _tr("Later"),
            "info",
        ):
            self._request_mo2_restart()


class EldenRingMo2SaveDiagnose(mobase.IPluginDiagnose):
    """Notifications about the Elden Ring save routes: Steam saves still hidden
    by an earlier launch, and a profile route that has no saves of its own
    while the Steam folder has some."""

    PendingRecovery = 0
    EmptyRoute = 1
    SetAsideSaves = 2

    def __init__(self, tool: EldenRingMo2SaveIsolation) -> None:
        super().__init__()
        self.__organizer = None
        self.__tool = tool

    def init(self, organizer: mobase.IOrganizer) -> bool:
        self.__organizer = organizer
        return True

    def name(self) -> str:
        return "Elden Ring MO2 Save Diagnose"

    def localizedName(self) -> str:
        return _tr("Elden Ring save checks")

    def author(self) -> str:
        return "MO2 Revamped"

    def description(self) -> str:
        return _tr("Warns about Elden Ring save routes that need attention.")

    def version(self) -> mobase.VersionInfo:
        return mobase.VersionInfo(1, 0, 0, mobase.ReleaseType.FINAL)

    def requirements(self) -> list:
        return [mobase.PluginRequirementFactory.gameDependency({"ELDEN RING", "ELDEN RING NIGHTREIGN"})]

    def settings(self) -> list[mobase.PluginSetting]:
        return []

    @staticmethod
    def _account_folders(root: Path) -> list[Path]:
        try:
            return [
                entry
                for entry in root.iterdir()
                if entry.is_dir() and len(entry.name) == 17 and entry.name.isdigit()
            ]
        except OSError:
            return []

    @staticmethod
    def _has_saves(root: Path) -> bool:
        try:
            for account in EldenRingMo2SaveDiagnose._account_folders(root):
                for entry in account.iterdir():
                    if entry.is_file() and entry.name.casefold().startswith(_game()["stem"].casefold() + "."):
                        return True
        except OSError:
            pass
        return False

    @staticmethod
    def _recovery_folder() -> Path | None:
        # this install's recovery folder, found as the game plugin finds it:
        # beside the Steam save folder, or beside its target when that folder
        # links to another drive
        global_saves = EldenRingMo2SaveIsolation._global_save_directory()
        parent = global_saves.parent
        try:
            target = global_saves.resolve()
            if (
                os.path.splitdrive(str(target))[0].casefold()
                != os.path.splitdrive(str(parent.resolve()))[0].casefold()
            ):
                parent = target.parent
            install_root = Path(__file__).resolve().parents[2]  # plugins/eldenring_mo2_tools/..
            identity = os.path.normcase(str(install_root.resolve()))
        except (IndexError, OSError, RuntimeError):
            return None
        token = hashlib.sha256(
            (identity + _game()["scope"]).encode("utf-8", errors="replace")
        ).hexdigest()[:24]
        return parent / ".MO2RevampedSaveRecovery" / token

    @staticmethod
    def _pending_sessions() -> list[Path]:
        # while the game runs its own session hides the saves on purpose
        names = _running_process_names()
        if names is None or _game()["process"] in names:
            return []
        recovery = EldenRingMo2SaveDiagnose._recovery_folder()
        sessions = []
        try:
            if recovery is not None and recovery.is_dir():
                for session in recovery.iterdir():
                    # hidden account folders; the record, its lock file and
                    # output set aside are not. A launch outside the VFS whose
                    # route saves are not back yet is pending with no folder at
                    # all (the Steam folder was empty), as the game plugin and
                    # the copy check count it
                    if session.is_dir() and (
                        any(
                            child.is_dir() and child.name != "unrouted-global"
                            for child in session.iterdir()
                        )
                        or EldenRingMo2SaveDiagnose._swap_not_returned(session)
                    ):
                        sessions.append(session)
        except OSError:
            pass
        return sessions

    @staticmethod
    def _swap_not_returned(session: Path) -> bool:
        try:
            manifest = json.loads((session / "session.json").read_text(encoding="utf-8"))
            swap = manifest.get("swap")
        except (OSError, UnicodeError, ValueError, AttributeError):
            return False
        return isinstance(swap, dict) and not swap.get("returned")

    @staticmethod
    def _set_aside_folders() -> list[Path]:
        """Save folders a restore found in the way of the Steam saves and kept
        in the recovery folder (unrouted-global) for the user to look at."""
        recovery = EldenRingMo2SaveDiagnose._recovery_folder()
        folders = []
        try:
            if recovery is not None and recovery.is_dir():
                for session in recovery.iterdir():
                    unrouted = session / "unrouted-global"
                    if unrouted.is_dir() and any(unrouted.iterdir()):
                        folders.append(unrouted)
        except OSError:
            pass
        return folders

    def _active_route(self) -> tuple[str, Path] | None:
        try:
            profile = self.__organizer.profile()
            if profile is None:
                return None
            directory = Path(profile.absolutePath())
        except (AttributeError, RuntimeError):
            return None
        tool = EldenRingMo2SaveIsolation
        # with the fallback the game plugin applies: no stored mode and
        # profile-specific saves off plays from the Steam folder
        mode = tool._read_mode(profile)
        return mode, tool._save_directory_for_selection(directory, mode, None)

    def _follow_managed_game(self) -> bool:
        # MO2 may ask before the tool has seen the managed game: without this
        # a Nightreign instance would be checked against Elden Ring's folders
        try:
            game = self.__organizer.managedGame() if self.__organizer else None
            key = game.gameShortName().casefold() if game else ""
        except Exception:
            return False
        if key not in _GAMES:
            return False
        EldenRingMo2SaveIsolation._game_key = key
        return True

    def activeProblems(self) -> list[int]:
        if not self._follow_managed_game():
            return []
        problems = []
        if self._pending_sessions():
            problems.append(self.PendingRecovery)
        if self._set_aside_folders():
            problems.append(self.SetAsideSaves)
        route = self._active_route()
        if route is not None:
            mode, root = route
            if (
                mode != EldenRingMo2SaveIsolation.GlobalShared
                and not self._has_saves(root)
                and self._has_saves(EldenRingMo2SaveIsolation._global_save_directory())
            ):
                problems.append(self.EmptyRoute)
        return problems

    def shortDescription(self, key: int) -> str:
        self._follow_managed_game()
        if key == self.PendingRecovery:
            return _tr("Steam saves from an earlier launch are still hidden")
        if key == self.SetAsideSaves:
            return _tr("Save folders were set aside in the recovery folder")
        return _tr("This profile has no Elden Ring saves of its own yet")

    def fullDescription(self, key: int) -> str:
        self._follow_managed_game()
        if key == self.PendingRecovery:
            sessions = "<br>".join(str(session) for session in self._pending_sessions())
            return _tr(
                "<p>MO2 hides the Steam save folders while the game runs with "
                "isolated saves and brings them back when it closes. A launch that "
                "did not finish (MO2 or Windows closed while playing, a crash) left "
                "them hidden.</p>"
                "<p>Close Elden Ring and start MO2 again: it restores them on its "
                "own before the next launch. Until then they are safe in:</p>"
                "<p>{sessions}</p>"
                "<p>Don't start the game from Steam meanwhile: it would not see "
                "those characters.</p>"
            ).format(sessions=sessions)
        if key == self.SetAsideSaves:
            folders = "<br>".join(str(folder) for folder in self._set_aside_folders())
            return _tr(
                "<p>When MO2 put back the Steam saves it had hidden for a "
                "launch, a save folder had appeared in their place: the game "
                "started from Steam meanwhile, or wrote a save outside the MO2 "
                "route. MO2 did not delete it; it is kept in:</p>"
                "<p>{folders}</p>"
                "<p>If it holds progress you want, close the game and copy its "
                "files back. Delete the folder once you no longer need it to "
                "clear this notice.</p>"
            ).format(folders=folders)
        route = self._active_route()
        folder = str(route[1]) if route is not None else ""
        return _tr(
            "<p>The save route this profile uses has no Elden Ring saves yet, "
            "while the Steam save folder has some. The game will start without "
            "your existing characters, and a new character is saved only to this "
            "route.</p>"
            "<p>To play an existing character here, open Tools &gt; Save isolation "
            "and use Transfer a save, or create or import a named save "
            "profile. To use the Steam saves directly, choose the global route "
            "there.</p>"
            "<p>Route: {folder}</p>"
        ).format(folder=folder)

    def hasGuidedFix(self, key: int) -> bool:
        return key == self.EmptyRoute

    def startGuidedFix(self, key: int) -> None:
        if key == self.EmptyRoute:
            self.__tool.display()


def createPlugins() -> list:
    """The save-isolation tool and its save checks, as MO2 expects them."""
    tool = EldenRingMo2SaveIsolation()
    diagnose = EldenRingMo2SaveDiagnose(tool)
    tool._save_diagnose = diagnose
    return [tool, diagnose]
