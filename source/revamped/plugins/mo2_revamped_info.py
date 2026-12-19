"""MO2 Revamped help, credits, and runtime information."""

from __future__ import annotations

import os
import platform
import re
from urllib.parse import quote
import sys
import tempfile
import traceback
import zipfile
from datetime import datetime, timezone
from pathlib import Path

import mobase
from PyQt6 import QtCore
from PyQt6.QtCore import QCoreApplication, Qt, qCritical
from PyQt6.QtGui import QFontDatabase, QAction, QDesktopServices, QIcon, QPixmap
from PyQt6.QtWidgets import (
    QApplication,
    QDialog,
    QDialogButtonBox,
    QFileDialog,
    QFrame,
    QGridLayout,
    QHBoxLayout,
    QLabel,
    QListWidget,
    QListWidgetItem,
    QPlainTextEdit,
    QMenu,
    QMessageBox,
    QPushButton,
    QTabWidget,
    QTextBrowser,
    QVBoxLayout,
    QWidget,
)

# MO2 installs translations/revamped_<language>.qm; the source text is English.
_TR_CONTEXT = "Mo2RevampedInfo"


def _tr(text: str) -> str:
    return QCoreApplication.translate(_TR_CONTEXT, text)


class Mo2RevampedInfo(mobase.IPluginTool):
    """Add an About entry and clearer help for MO2's existing toolbar buttons."""

    def __init__(self):
        super().__init__()
        self._organizer = None
        self._parent_widget = None
        self._about_action = None
        self._diagnostics_action = None

    def init(self, organizer: mobase.IOrganizer) -> bool:
        self._organizer = organizer
        organizer.onUserInterfaceInitialized(self._initialize_main_window)
        return True

    def name(self) -> str:
        return "MO2 Revamped Information"

    def localizedName(self) -> str:
        return self.name()

    def author(self) -> str:
        return "ArialSenki"

    def description(self) -> str:
        return _tr("About, credits, component versions, and clearer help for MO2 Revamped.")

    def version(self) -> mobase.VersionInfo:
        return mobase.VersionInfo(1, 0, 0, 0)

    def requirements(self):
        return []

    def settings(self) -> list[mobase.PluginSetting]:
        return []

    def enabledByDefault(self) -> bool:
        return True

    def displayName(self) -> str:
        return _tr("About MO2 Revamped")

    def tooltip(self) -> str:
        return _tr("View MO2 Revamped features, component versions, credits, and licenses.")

    def icon(self) -> QIcon:
        return QIcon()

    def setParentWidget(self, widget) -> None:
        self._parent_widget = widget

    def display(self) -> None:
        self._show_about(self._parent_widget)

    def _initialize_main_window(self, main_window) -> None:
        self._parent_widget = main_window
        for object_name, tooltip, whats_this in (
            (
                "actionNexus",
                _tr("Nexus Mods: open the website to browse mods for the active game."),
                _tr("Opens Nexus Mods in your browser. The content depends on the active game and your account."),
            ),
            (
                "actionNotifications",
                _tr("MO2 notifications: review detected errors and setup recommendations."),
                _tr("Opens MO2 notifications. The icon can be highlighted when there are problems worth reviewing."),
            ),
            (
                "actionEndorseMO",
                _tr("Support MO2 Revamped on Nexus Mods."),
                _tr("Opens the options to endorse or not endorse MO2 Revamped on its Nexus Mods page."),
            ),
            (
                "actionHelp",
                _tr("MO2 help: guides and support links. Use \"About MO2 Revamped\" to see this edition, its components and credits."),
                _tr("Opens the help options. \"About MO2 Revamped\" describes this edition, its features, components and licenses."),
            ),
        ):
            action = main_window.findChild(QAction, object_name)
            if action is not None:
                action.setToolTip(tooltip)
                action.setStatusTip(tooltip)
                action.setWhatsThis(whats_this)

        help_menu = main_window.findChild(QMenu, "menuHelp")
        if help_menu is None:
            return
        about_found = False
        diagnostics_found = False
        for action in help_menu.actions():
            if action.objectName() == "mo2RevampedAboutAction":
                self._about_action = action
                about_found = True
            elif action.objectName() == "mo2RevampedDiagnosticsAction":
                self._diagnostics_action = action
                diagnostics_found = True
        if not about_found:
            help_menu.addSeparator()
            self._about_action = QAction(_tr("About MO2 Revamped…"), main_window)
            self._about_action.setObjectName("mo2RevampedAboutAction")
            self._about_action.setToolTip(
                _tr("MO2 Revamped information, features, components and credits.")
            )
            self._about_action.triggered.connect(
                lambda _checked=False: self._show_about(main_window)
            )
            help_menu.addAction(self._about_action)
        if not diagnostics_found:
            self._diagnostics_action = QAction(
                _tr("Create MO2 Revamped bug report…"), main_window
            )
            self._diagnostics_action.setObjectName("mo2RevampedDiagnosticsAction")
            self._diagnostics_action.setToolTip(
                _tr("Saves a report with the MO2, USVFS and Elden Ring bridge logs.")
            )
            self._diagnostics_action.triggered.connect(
                lambda _checked=False: self._create_diagnostics_bundle(main_window)
            )
            help_menu.addAction(self._diagnostics_action)

    def _context_text(self) -> str:
        game_name = _tr("Not detected")
        profile_name = _tr("Not selected")
        try:
            game = self._organizer.managedGame()
            if game is not None:
                game_name = game.gameName()
        except Exception:
            pass
        try:
            profile = self._organizer.profile()
            if profile is not None:
                profile_name = profile.name()
        except Exception:
            pass
        return _tr("Active game: {game}<br>Active profile: {profile}").format(
            game=game_name, profile=profile_name
        )

    @staticmethod
    def _browser(html: str, parent) -> QTextBrowser:
        browser = QTextBrowser(parent)
        browser.setOpenExternalLinks(False)
        browser.setOpenLinks(False)
        browser.setReadOnly(True)
        browser.setHtml(html)
        browser.anchorClicked.connect(QDesktopServices.openUrl)
        return browser

    @staticmethod
    def _about_page_intro(title: str, description: str, parent: QWidget) -> QFrame:
        intro = QFrame(parent)
        intro.setObjectName("mo2RevampedAboutPageIntro")
        intro_layout = QVBoxLayout(intro)
        intro_layout.setContentsMargins(14, 10, 14, 10)
        intro_layout.setSpacing(3)

        heading = QLabel(title, intro)
        heading.setObjectName("mo2RevampedAboutPageTitle")
        intro_layout.addWidget(heading)

        text = QLabel(description, intro)
        text.setObjectName("mo2RevampedAboutPageDescription")
        text.setWordWrap(True)
        intro_layout.addWidget(text)
        return intro

    @staticmethod
    def _about_feature(title: str, description: str, parent: QWidget) -> QFrame:
        card = QFrame(parent)
        card.setObjectName("mo2RevampedAboutFeatureCard")
        card_layout = QVBoxLayout(card)
        card_layout.setContentsMargins(13, 11, 13, 11)
        card_layout.setSpacing(5)

        heading = QLabel(title, card)
        heading.setObjectName("mo2RevampedAboutFeatureTitle")
        heading.setWordWrap(True)
        card_layout.addWidget(heading)

        text = QLabel(description, card)
        text.setObjectName("mo2RevampedAboutFeatureText")
        text.setWordWrap(True)
        # the text starts under the title instead of floating in the card
        text.setAlignment(Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignTop)
        card_layout.addWidget(text, 1)
        return card

    def _show_about(self, parent) -> None:
        dialog = QDialog(parent)
        dialog.setObjectName("MO2RevampedAboutDialog")
        dialog.setWindowTitle(_tr("About MO2 Revamped"))
        dialog.setMinimumSize(820, 620)
        dialog.resize(920, 700)
        dialog.setWindowFlag(Qt.WindowType.WindowContextHelpButtonHint, False)

        layout = QVBoxLayout(dialog)
        layout.setContentsMargins(16, 16, 16, 14)
        layout.setSpacing(12)

        header_card = QFrame(dialog)
        header_card.setObjectName("mo2RevampedAboutHeaderCard")
        header_layout = QHBoxLayout(header_card)
        header_layout.setContentsMargins(14, 12, 16, 12)
        header_layout.setSpacing(14)

        logo = QLabel(header_card)
        logo.setObjectName("mo2RevampedAboutLogo")
        logo.setFixedSize(62, 62)
        logo.setAlignment(Qt.AlignmentFlag.AlignCenter)
        try:
            # the large logo built into ModOrganizer.exe first, so it always
            # matches the program; the loose files are older builds' fallback
            pixmap = QPixmap(":/MO/gui/app_icon")
            app_dir = QApplication.applicationDirPath()
            if pixmap.isNull():
                pixmap = QPixmap(os.path.join(app_dir, "resources", "mo_icon.png"))
            if pixmap.isNull():
                pixmap = QPixmap(os.path.join(app_dir, "splash.png"))
            if not pixmap.isNull():
                logo.setPixmap(pixmap.scaled(
                    42,
                    42,
                    Qt.AspectRatioMode.KeepAspectRatio,
                    Qt.TransformationMode.SmoothTransformation,
                ))
        except Exception:
            pass
        header_layout.addWidget(logo)

        header_text = QWidget(header_card)
        header_text.setObjectName("mo2RevampedAboutHeaderText")
        header_text_layout = QVBoxLayout(header_text)
        header_text_layout.setContentsMargins(0, 0, 0, 0)
        header_text_layout.setSpacing(3)

        title = QLabel("Mod Organizer 2: Revamped", header_text)
        title.setObjectName("mo2RevampedAboutHeaderTitle")
        header_text_layout.addWidget(title)

        subtitle = QLabel(
            _tr("A community edition with interface improvements and tools "
                "specialized for Elden Ring."),
            header_text,
        )
        subtitle.setObjectName("mo2RevampedAboutHeaderSubtitle")
        subtitle.setWordWrap(True)
        header_text_layout.addWidget(subtitle)

        metadata = QHBoxLayout()
        metadata.setContentsMargins(0, 2, 0, 0)
        metadata.setSpacing(14)
        edition = QLabel(_tr("Revamped edition  ·  ArialSenki"), header_text)
        edition.setObjectName("mo2RevampedAboutHeaderMeta")
        metadata.addWidget(edition)

        context = QLabel(
            self._context_text().replace("<br>", "  ·  "), header_text
        )
        context.setObjectName("mo2RevampedAboutHeaderContext")
        context.setTextFormat(Qt.TextFormat.PlainText)
        context.setWordWrap(True)
        metadata.addWidget(context, 1)
        header_text_layout.addLayout(metadata)
        header_layout.addWidget(header_text, 1)
        layout.addWidget(header_card)

        tabs = QTabWidget(dialog)
        tabs.setObjectName("mo2RevampedAboutTabs")
        overview_page = QWidget(dialog)
        overview_page.setObjectName("mo2RevampedAboutOverviewPage")
        overview_layout = QVBoxLayout(overview_page)
        overview_layout.setContentsMargins(14, 14, 14, 12)
        overview_layout.setSpacing(11)

        overview_layout.addWidget(
            self._about_page_intro(
                _tr("What Revamped adds"),
                _tr("Keeps the Mod Organizer 2 workflow and adds tools to install "
                    "mods, separate setups and recognize each environment more easily."),
                overview_page,
            )
        )

        feature_grid = QGridLayout()
        feature_grid.setContentsMargins(0, 0, 0, 0)
        feature_grid.setHorizontalSpacing(10)
        feature_grid.setVerticalSpacing(10)
        feature_grid.addWidget(
            self._about_feature(
                _tr("Mod installation"),
                _tr("Detects Elden Ring paths and recognizes nested folders to "
                    "install mods and native add-ons."),
                overview_page,
            ),
            0,
            0,
        )
        feature_grid.addWidget(
            self._about_feature(
                _tr("Profiles and saves"),
                _tr("Organizes profiles and, for Elden Ring, can route saves per "
                    "profile."),
                overview_page,
            ),
            0,
            1,
        )
        feature_grid.addWidget(
            self._about_feature(
                _tr("Independent instances"),
                _tr("Choose global or portable setups. You can also create an "
                    "isolated MO2 copy for Elden Ring."),
                overview_page,
            ),
            1,
            0,
        )
        feature_grid.addWidget(
            self._about_feature(
                _tr("Interface and diagnostics"),
                _tr("Includes Windows 11 style themes (Light, Dark and Dark Black) "
                    "with Fluent icons, plus tools to prepare diagnostic reports."),
                overview_page,
            ),
            1,
            1,
        )
        # cards keep their natural height; spare room goes below them
        overview_layout.addLayout(feature_grid)
        overview_layout.addStretch(1)

        compatibility_note = QLabel(
            _tr("Elden Ring-specific features are only enabled in an instance "
                "for that game."),
            overview_page,
        )
        compatibility_note.setObjectName("mo2RevampedAboutCompatibilityNote")
        compatibility_note.setWordWrap(True)
        overview_layout.addWidget(compatibility_note)
        tabs.addTab(overview_page, _tr("Revamped"))
        components_page = QWidget(dialog)
        components_page.setObjectName("mo2RevampedAboutComponentsPage")
        components_layout = QVBoxLayout(components_page)
        components_layout.setContentsMargins(14, 14, 14, 12)
        components_layout.setSpacing(11)

        components_layout.addWidget(
            self._about_page_intro(
                _tr("Included components"),
                _tr("Versions and tools that are part of this copy of MO2 Revamped."),
                components_page,
            )
        )

        components_grid = QGridLayout()
        components_grid.setContentsMargins(0, 0, 0, 0)
        components_grid.setHorizontalSpacing(10)
        components_grid.setVerticalSpacing(10)
        components_grid.addWidget(
            self._about_feature(
                _tr("MO2 base"),
                _tr("Mod Organizer 2 · 2.5.2\nQt and PyQt · 6.7.1\nPython · 3.12.15\nOpenSSL · 3.5.9"),
                components_page,
            ),
            0,
            0,
        )
        components_grid.addWidget(
            self._about_feature(
                _tr("Virtual file system"),
                "USVFS · 0.5.7.2\n"
                + _tr("Deploys mods virtually without changing the game's "
                      "original files."),
                components_page,
            ),
            0,
            1,
        )
        components_grid.addWidget(
            self._about_feature(
                _tr("Elden Ring tools"),
                _tr("Game plugin · {plugin}\nNative bridge · {bridge}\n"
                    "Archive installer · {installer}").format(
                    plugin="0.5.0-alpha.75", bridge="0.5.0-alpha.35", installer="alpha.72"
                ),
                components_page,
            ),
            1,
            0,
        )
        components_grid.addWidget(
            self._about_feature(
                _tr("Profiles and interface"),
                _tr("Save isolation · {saves}\nStartup options · {startup}\n"
                    "Fluent themes · Light, Dark and Dark Black").format(
                    saves="alpha.76", startup="0.5.0.64"
                ),
                components_page,
            ),
            1,
            1,
        )
        # cards keep their natural height; spare room goes below them
        components_layout.addLayout(components_grid)
        components_layout.addStretch(1)

        component_versions_note = QLabel(
            _tr("These are the versions included in this build; they are not "
                "necessarily the latest versions available."),
            components_page,
        )
        component_versions_note.setObjectName("mo2RevampedAboutVersionsNote")
        component_versions_note.setWordWrap(True)
        components_layout.addWidget(component_versions_note)
        tabs.addTab(components_page, _tr("Components"))
        credits_page = QWidget(dialog)
        credits_page.setObjectName("mo2RevampedAboutCreditsPage")
        credits_layout = QVBoxLayout(credits_page)
        credits_layout.setContentsMargins(14, 14, 14, 12)
        credits_layout.setSpacing(11)

        credits_layout.addWidget(
            self._about_page_intro(
                _tr("Credits and licenses"),
                _tr("Information about this community edition, the base project and its legal notices."),
                credits_page,
            )
        )

        credits_grid = QGridLayout()
        credits_grid.setContentsMargins(0, 0, 0, 0)
        credits_grid.setHorizontalSpacing(10)
        credits_grid.setVerticalSpacing(10)
        credits_grid.addWidget(
            self._about_feature(
                _tr("Revamped authorship"),
                "MO2 Revamped · ArialSenki\n" + _tr("Independent community edition."),
                credits_page,
            ),
            0,
            0,
        )
        credits_grid.addWidget(
            self._about_feature(
                _tr("Base project"),
                _tr("Based on Mod Organizer 2 and its contributions. Revamped is not "
                    "an official release from the MO2 team."),
                credits_page,
            ),
            0,
            1,
        )
        credits_layout.addLayout(credits_grid)

        license_card = QFrame(credits_page)
        license_card.setObjectName("mo2RevampedAboutLicenseCard")
        license_layout = QVBoxLayout(license_card)
        license_layout.setContentsMargins(13, 11, 13, 10)
        license_layout.setSpacing(5)
        license_title = QLabel(_tr("Licenses and source code"), license_card)
        license_title.setObjectName("mo2RevampedAboutLicenseTitle")
        license_layout.addWidget(license_title)
        license_note = QLabel(
            _tr("The authorship notices and licenses of MO2 and its dependencies are "
                "kept. See the licenses folder next to the program."),
            license_card,
        )
        license_note.setObjectName("mo2RevampedAboutLicenseText")
        license_note.setWordWrap(True)
        license_layout.addWidget(license_note)
        source_links = self._browser(
            "<p><a href=\"https://github.com/ModOrganizer2/modorganizer\">"
            + _tr("Original Mod Organizer 2 project and source code")
            + "</a><br/><a href=\"https://github.com/ModOrganizer2/usvfs\">"
            + _tr("USVFS source code")
            + "</a></p>",
            license_card,
        )
        source_links.setObjectName("mo2RevampedAboutSourceLinks")
        source_links.setFrameShape(QFrame.Shape.NoFrame)
        source_links.setMinimumHeight(58)
        license_layout.addWidget(source_links)
        credits_layout.addWidget(license_card, 1)
        tabs.addTab(credits_page, _tr("Credits and licenses"))

        diagnostics_page = QWidget(dialog)
        diagnostics_page.setObjectName("mo2RevampedAboutDiagnosticsPage")
        diagnostics_layout = QVBoxLayout(diagnostics_page)
        diagnostics_layout.setContentsMargins(14, 14, 14, 12)
        diagnostics_layout.setSpacing(11)

        diagnostics_layout.addWidget(
            self._about_page_intro(
                _tr("Bug reports"),
                _tr("Collects the logs needed to help locate MO2 Revamped problems."),
                diagnostics_page,
            )
        )

        diagnostics_grid = QGridLayout()
        diagnostics_grid.setContentsMargins(0, 0, 0, 0)
        diagnostics_grid.setHorizontalSpacing(10)
        diagnostics_grid.setVerticalSpacing(10)
        diagnostics_grid.addWidget(
            self._about_feature(
                _tr("Report contents"),
                _tr("Includes the main MO2 log, recent USVFS logs and the current and "
                    "previous Elden Ring bridge logs when available, along with program, "
                    "system, game and instance versions."),
                diagnostics_page,
            ),
            0,
            0,
        )
        diagnostics_grid.addWidget(
            self._about_feature(
                _tr("Privacy"),
                _tr("Mods, downloads, saves, and memory dumps are not included. "
                    "Logs can contain Windows paths and profile names; review them "
                    "before sharing."),
                diagnostics_page,
            ),
            0,
            1,
        )
        diagnostics_grid.addWidget(
            self._about_feature(
                _tr("If MO2 does not start"),
                _tr("Attach the latest installer log shown in its error message. "
                    "If MO2 closes unexpectedly, also keep the file from crashDumps."),
                diagnostics_page,
            ),
            1,
            0,
            1,
            2,
        )
        diagnostics_layout.addLayout(diagnostics_grid, 1)

        create_report_button = QPushButton(
            _tr("Create MO2 Revamped bug report…"), diagnostics_page
        )
        create_report_button.setObjectName("mo2RevampedAboutDiagnosticsButton")
        create_report_button.clicked.connect(
            lambda _checked=False: self._create_diagnostics_bundle(dialog)
        )
        report_button_row = QHBoxLayout()
        report_button_row.setContentsMargins(0, 0, 0, 0)
        report_button_row.addStretch(1)
        report_button_row.addWidget(create_report_button)
        diagnostics_layout.addLayout(report_button_row)
        tabs.addTab(diagnostics_page, _tr("Diagnostics"))
        layout.addWidget(tabs, 1)

        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Close, dialog)
        buttons.rejected.connect(dialog.reject)
        buttons.accepted.connect(dialog.accept)
        buttons.button(QDialogButtonBox.StandardButton.Close).clicked.connect(
            dialog.accept
        )
        layout.addWidget(buttons)
        dialog.exec()

    @staticmethod
    def _safe_text(value) -> str:
        try:
            return str(value)
        except Exception:
            return "unavailable"

    def _diagnostics_context(self) -> str:
        app_dir = Path(QApplication.applicationDirPath())
        game_name = "Not detected"
        profile_name = "Not selected"
        profile_path = "Not available"
        game_path = "Not available"
        game_data_path = "Not available"
        try:
            game = self._organizer.managedGame()
            if game is not None:
                game_name = self._safe_text(game.gameName())
                try:
                    game_path = self._safe_text(game.gameDirectory().absolutePath())
                except Exception:
                    pass
                try:
                    game_data_path = self._safe_text(game.dataDirectory().absolutePath())
                except Exception:
                    pass
        except Exception:
            pass
        try:
            profile = self._organizer.profile()
            if profile is not None:
                profile_name = self._safe_text(profile.name())
                profile_path = self._safe_text(profile.absolutePath())
        except Exception:
            pass

        mode = "Standard (global instance)"
        if (app_dir / "eldenring-only.portable").is_file():
            mode = "Isolated portable - Elden Ring only"
        elif (app_dir / "portable.txt").is_file():
            mode = "Portable"

        try:
            pyqt_version = QtCore.PYQT_VERSION_STR
        except Exception:
            pyqt_version = "Unavailable"
        try:
            qt_version = QtCore.qVersion()
        except Exception:
            qt_version = "Unavailable"
        try:
            import ssl
            openssl_version = ssl.OPENSSL_VERSION
        except Exception:
            openssl_version = "Unavailable"

        return "\n".join(
            (
                "MO2 Revamped diagnostic report",
                f"Created UTC: {datetime.now(timezone.utc).isoformat()}",
                "Package: MO2 Revamped 1.0.2 (based on MO2 2.5.2)",
                "Base: Mod Organizer 2.5.2",
                "USVFS: 0.5.7.2",
                f"Windows: {platform.platform()}",
                f"Architecture: {platform.machine()}",
                f"Python: {sys.version.replace(os.linesep, ' ')}",
                f"OpenSSL: {openssl_version}",
                f"Qt: {qt_version}",
                f"PyQt: {pyqt_version}",
                f"Application directory: {app_dir}",
                f"Instance directory: {self._organizer_path('basePath')}",
                f"Mods directory: {self._organizer_path('modsPath')}",
                f"Downloads directory: {self._organizer_path('downloadsPath')}",
                f"Overwrite directory: {self._organizer_path('overwritePath')}",
                f"Instance mode: {mode}",
                f"Active game: {game_name}",
                f"Game directory: {game_path}",
                f"Game data directory: {game_data_path}",
                f"Active profile: {profile_name}",
                f"Profile directory: {profile_path}",
                "Elden Ring game plugin: 0.5.0-alpha.75",
                "Native bridge: 0.5.0-alpha.35",
                "Archive layout installer: alpha.72",
                "Save isolation: alpha.76",
                "Startup options: 0.5.0.64",
                "",
                "Review this report and the included logs before sharing; paths and profile names may identify your Windows account.",
            )
        )

    def _organizer_path(self, method_name: str) -> str:
        try:
            value = getattr(self._organizer, method_name)()
            if hasattr(value, "absolutePath"):
                value = value.absolutePath()
            return self._safe_text(value)
        except Exception:
            return "Not available"

    def _diagnostic_log_dir(self) -> Path:
        # MO2 writes its logs into the instance folder: beside the program for
        # a portable instance, under %LOCALAPPDATA%\ModOrganizer for a global one
        try:
            log_dir = Path(self._organizer.basePath()) / "logs"
            if log_dir.is_dir():
                return log_dir
        except Exception:
            pass
        return Path(QApplication.applicationDirPath()) / "logs"

    def _diagnostic_log_files(self) -> list[tuple[str, Path]]:
        log_dir = self._diagnostic_log_dir()
        candidates: list[tuple[str, Path]] = []
        main_log = log_dir / "mo_interface.log"
        if main_log.is_file():
            candidates.append(("logs/mo_interface.log", main_log))

        if log_dir.is_dir():
            def modified(path: Path) -> float:
                # a log removed meanwhile sorts last instead of failing the report
                try:
                    return path.stat().st_mtime
                except OSError:
                    return 0.0

            usvfs_logs = sorted(
                log_dir.glob("usvfs-*.log"),
                key=modified,
                reverse=True,
            )
            candidates.extend(
                (f"logs/{path.name}", path) for path in usvfs_logs[:3]
            )
            memory_log = log_dir / "memory_diagnostics.log"
            if memory_log.is_file():
                candidates.append(("logs/memory_diagnostics.log", memory_log))

        temp_dir = Path(tempfile.gettempdir())
        for archive_name, filename in (
            ("bridge/current.log", "EldenRingMO2Bridge.log"),
            ("bridge/previous.log", "EldenRingMO2Bridge.previous.log"),
        ):
            path = temp_dir / filename
            if path.is_file():
                candidates.append((archive_name, path))
        return candidates

    @staticmethod
    def _show_report_notice(
        parent, object_name: str, title: str, heading: str, details: str
    ) -> None:
        message = QMessageBox(parent)
        message.setObjectName(object_name)
        message.setOption(QMessageBox.Option.DontUseNativeDialog, True)
        message.setWindowTitle(title)
        message.setIcon(QMessageBox.Icon.NoIcon)
        message.setText(heading)
        message.setInformativeText(details)
        message.setStandardButtons(QMessageBox.StandardButton.Ok)
        message.setDefaultButton(QMessageBox.StandardButton.Ok)
        message.setEscapeButton(QMessageBox.StandardButton.Ok)
        accept_button = message.button(QMessageBox.StandardButton.Ok)
        if accept_button is not None:
            accept_button.setText(_tr("OK"))
            accept_button.setObjectName("mo2RevampedReportAcceptButton")
        for label_name in ("qt_msgbox_label", "qt_msgbox_informativelabel"):
            label = message.findChild(QLabel, label_name)
            if label is not None:
                label.setWordWrap(True)
        message.exec()

    LogLines = {"logs/mo_interface.log": 3000}
    DefaultLogLines = 800

    @staticmethod
    def _log_tail(path: Path, lines: int) -> tuple[str, int, bool]:
        """The last lines of a log, its size, and whether lines were left out.
        Only the end of the file is read: mo_interface.log can grow to
        hundreds of MiB in a long session."""
        if not path.is_file() or path.is_symlink() or path.is_junction():
            raise OSError("Not a regular log file")
        with path.open("rb") as stream:
            size = os.fstat(stream.fileno()).st_size
            window = min(size, max(256 * 1024, lines * 400))
            bom = stream.read(2)
            stream.seek(size - window)
            data = stream.read(window)
        encoding = {b"\xff\xfe": "utf-16-le", b"\xfe\xff": "utf-16-be"}.get(bom, "utf-8-sig")
        text = data.decode(encoding, errors="replace").lstrip("\ufeff").replace("\x00", "")
        parts = text.splitlines()
        # the first line of a window that starts mid-file is cut
        if window < size and parts:
            parts = parts[1:]
        cut = window < size or len(parts) > lines
        return "\n".join(parts[-lines:]) + "\n", size, cut

    def _build_report(self) -> list[tuple[str, str]]:
        """Every file of the report with its anonymized text, in order."""
        redact = _Redactor()
        files = [("report.txt", redact(self._diagnostics_context()))]
        included = []
        errors = []
        for archive_name, source in self._diagnostic_log_files():
            if archive_name.lower().startswith("logs/usvfs-"):
                archive_name = f"logs/usvfs-{len(files)}.log"
            limit = self.LogLines.get(archive_name, self.DefaultLogLines)
            try:
                text, size, cut = self._log_tail(source, limit)
                modified = datetime.fromtimestamp(
                    source.stat().st_mtime, timezone.utc
                ).isoformat(timespec="seconds")
            except OSError as error:
                errors.append(f"Could not read {archive_name}: {error}")
                continue
            if cut:
                text = f"[MO2 Revamped report: only the last {limit} lines]\n" + text
            files.append((archive_name, redact(text)))
            included.append(
                f"{archive_name}\tmodified UTC {modified}\t{size} bytes"
                + (f"\tlast {limit} lines" if cut else "")
            )
        files.append((
            "included-files.txt",
            redact("\n".join(included + errors) or "No log files were available.") + "\n",
        ))
        return files

    def _create_diagnostics_bundle(self, parent) -> None:
        QApplication.setOverrideCursor(Qt.CursorShape.WaitCursor)
        try:
            files = self._build_report()
        except Exception as error:
            QApplication.restoreOverrideCursor()
            self._report_failed(parent, error, None)
            return
        QApplication.restoreOverrideCursor()
        _ReportPreview(parent, files, lambda dialog: self._save_report(dialog, files)).exec()

    def _save_report(self, parent, files: list[tuple[str, str]],
                     prefix: str = "MO2-Revamped-Report-") -> bool:
        filename = prefix + datetime.now().strftime(
            "%Y%m%d-%H%M%S"
        ) + ".zip"
        initial_path = Path.home() / "Desktop" / filename
        save_dialog = QFileDialog(parent)
        save_dialog.setObjectName("MO2RevampedReportSaveDialog")
        save_dialog.setWindowTitle(_tr("Save MO2 Revamped report"))
        save_dialog.setAcceptMode(QFileDialog.AcceptMode.AcceptSave)
        save_dialog.setFileMode(QFileDialog.FileMode.AnyFile)
        save_dialog.setNameFilters([_tr("ZIP archive (*.zip)")])
        save_dialog.setDefaultSuffix("zip")
        save_dialog.setDirectory(str(initial_path.parent))
        save_dialog.selectFile(initial_path.name)
        save_label = _tr("Save")
        save_dialog.setLabelText(QFileDialog.DialogLabel.LookIn, _tr("Save in:"))
        save_dialog.setLabelText(QFileDialog.DialogLabel.FileName, _tr("File name:"))
        save_dialog.setLabelText(QFileDialog.DialogLabel.FileType, _tr("File type:"))
        save_dialog.setLabelText(QFileDialog.DialogLabel.Accept, save_label)
        save_dialog.setLabelText(QFileDialog.DialogLabel.Reject, _tr("Cancel"))
        for button in save_dialog.findChildren(QPushButton):
            if button.text().replace("&", "") == save_label:
                button.setObjectName("mo2RevampedReportSaveButton")
        save_dialog.setMinimumSize(760, 500)
        save_dialog.resize(860, 560)
        while True:
            if save_dialog.exec() != QDialog.DialogCode.Accepted:
                return False
            selected_files = save_dialog.selectedFiles()
            destination = selected_files[0] if selected_files else ""
            if not destination:
                return False
            if destination.casefold().endswith(".zip"):
                break
            # a name with another extension ("report.txt") gets .zip here, after
            # the dialog asked about overwriting the name as typed: ask again
            # for the file that will really be written
            destination += ".zip"
            if not Path(destination).exists():
                break
            answer = QMessageBox.question(
                parent,
                _tr("Save MO2 Revamped report"),
                _tr("{name} already exists. Do you want to replace it?").format(
                    name=Path(destination).name
                ),
            )
            if answer == QMessageBox.StandardButton.Yes:
                break
            save_dialog.selectFile(Path(destination).name)

        archive_started = False
        try:
            with zipfile.ZipFile(
                destination, "w", compression=zipfile.ZIP_DEFLATED
            ) as archive:
                archive_started = True
                for name, text in files:
                    archive.writestr(name, text.encode("utf-8"))
        except Exception as error:
            self._report_failed(parent, error, destination if archive_started else None)
            return False
        self._show_report_notice(
            parent,
            "MO2RevampedReportSuccessDialog",
            _tr("Report created"),
            _tr("The report was saved"),
            _tr("Location:\n{path}\n\nIt holds exactly what the preview showed.").format(
                path=destination
            ),
        )
        return True

    def _report_failed(self, parent, error: Exception, unfinished: str | None) -> None:
        # PyQt passes Qt's log functions ASCII only; a path with an accent
        # in the traceback must not stop this handler
        qCritical(
            (
                "MO2 Revamped: could not create diagnostic report.\n"
                + _Redactor()(traceback.format_exc())
            ).encode("ascii", "backslashreplace").decode("ascii")
        )
        # an unfinished ZIP is not left behind to be shared by mistake
        # (a file MO2 could not even open is left alone)
        if unfinished:
            try:
                Path(unfinished).unlink(missing_ok=True)
            except OSError:
                pass
        self._show_report_notice(
            parent,
            "MO2RevampedReportErrorDialog",
            _tr("Could not create the report"),
            _tr("MO2 Revamped could not save the bug report"),
            _tr("{error}\n\nCheck the MO2 log for details.").format(error=error),
        )


class _Redactor:
    """Takes private data out of a report's text: the Windows user name and
    the PC name, e-mail addresses, and Nexus keys, tokens and cookies."""

    Removed = "<removed>"

    def __init__(self):
        users = {
            os.environ.get("USERNAME", ""),
            Path.home().name,
            Path(os.environ.get("USERPROFILE", "")).name,
        }
        try:
            import getpass

            users.add(getpass.getuser())
        except Exception:
            pass
        # the profile folder's 8.3 name ("JANEDO~1") shows in Temp paths
        try:
            import ctypes

            profile = os.environ.get("USERPROFILE", "")
            if profile:
                buffer = ctypes.create_unicode_buffer(1024)
                if ctypes.windll.kernel32.GetShortPathNameW(profile, buffer, 1024):
                    users.add(Path(buffer.value).name)
        except Exception:
            pass
        computers = {
            os.environ.get("COMPUTERNAME", ""),
            platform.node(),
            os.environ.get("USERDOMAIN", ""),
        }
        # "a" or "pc" would wipe half the text: names that short are left
        self._users = sorted({u for u in users if len(u) >= 2}, key=len, reverse=True)
        self._computers = sorted(
            {c for c in computers if len(c) >= 2 and c.casefold() != "workgroup"},
            key=len, reverse=True,
        )
        secret = r"[^\s\"'&;,<>]+"
        self._secrets = [
            # Discard the whole link: CDN signatures may also be in the path.
            (re.compile(r"""(?i)(?:https?|nxm)(?::|%3a)(?:\\?/|%2f){2}[^\s"'<>]+"""),
             self.Removed),
            (re.compile(r"(?i)\b(?:sig(?:nature)?|x-amz-(?:signature|credential|security-token)|"
                        r"key-pair-id|policy|md5|expires|download_key)\b[\"']?\s*"
                        r"(?::|=|%3d)\s*[\"']?" + secret), self.Removed),
            # Nexus links and API requests: the download key and the account
            (re.compile(r"(?i)(\b(?:key|apikey|api_key|api-key|access_token|"
                        r"refresh_token|id_token|token|password|cooppassword|secret|session|"
                        r"code_verifier|client_secret|"
                        r"user_id|userid|username|user_name|steam_username|nexus_username|"
                        r"login)\b[\"']?\s*[=:]\s*[\"']?)" + secret), r"\1" + self.Removed),
            # the "Sign in with Nexus Mods" redirect and token request carry the
            # authorization code as a query or form parameter ("?code=...",
            # "&code=..."); "exit code: 5" and the like stay
            (re.compile(r"(?i)([?&#]code=)[^\s\"'&#<>]+"), r"\1" + self.Removed),
            # a Nexus API key: base64 pieces joined by "--" ("...==--...--...=="),
            # which can hold "/" and so isn't caught below
            (re.compile(r"(?<![A-Za-z0-9+/=])[A-Za-z0-9+/]{8,}={0,2}--[A-Za-z0-9+/]{8,}={0,2}"
                        r"(?:--[A-Za-z0-9+/]{8,}={0,2})+(?![A-Za-z0-9+/=])"), self.Removed),
            # Seamless Co-op's password, which may hold spaces: to the end of the
            # line or its closing quote, wherever the key is on the line (a log
            # line's middle, JSON, after a byte-order mark), not only at its start
            (re.compile(r"(?i)(\bcooppassword[\"']?[ \t]*[=:][ \t]*[\"']?)[^\r\n\"']+"),
             r"\1" + self.Removed),
            # a program's command line: "-password value", "--token \"two words\""
            # (a space, not "="; QSettings writes the inner quotes as \")
            (re.compile(r"(?i)((?<![\w-])--?(?:password|passwd|pass|pwd|token|apikey|"
                        r"api[-_]key|key|secret)(?![\w-])[ \t]+)"
                        r"(?:\\?\"[^\"\r\n]*?\\?\"|[^\s\"]+)"),
             r"\1" + self.Removed),
            # headers with keys and cookies, to the end of the line
            (re.compile(r"(?im)^(.*?\b(?:cookie|set-cookie|authorization|apikey)\s*:\s*).*$"),
             r"\1" + self.Removed),
            (re.compile(r"(?i)\b(bearer|basic)\s+[A-Za-z0-9._~+/=-]{8,}"), r"\1 " + self.Removed),
            # JSON web tokens
            (re.compile(r"\beyJ[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]*"),
             self.Removed),
            # a long run of mixed letters and digits is a key (a Nexus API key
            # is over a hundred): hashes are hexadecimal, paths have
            # separators and archive names have underscores or dots
            (re.compile(r"(?<![A-Za-z0-9+=_./\\-])(?=[A-Za-z0-9+=-]*[a-z])"
                        r"(?=[A-Za-z0-9+=-]*[A-Z])(?=[A-Za-z0-9+=-]*\d)"
                        r"(?!(?:[A-Za-z0-9+=]*-){5})"
                        r"[A-Za-z0-9+=-]{64,}(?![A-Za-z0-9+=_./\\-])"), self.Removed),
        ]
        # from the start of a run only, and at most 64 characters before the @
        # (the limit for an address): a long run without @ (base64, hex) is
        # tried once instead of from each of its characters
        self._email = re.compile(
            r"(?<![A-Za-z0-9._%+-])[A-Za-z0-9._%+-]{1,64}@[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)+"
        )
        # a SteamID64 (in Elden Ring's and other games' save paths) is the
        # player's public Steam profile
        self._steam = re.compile(r"(?<!\d)7656119\d{10}(?!\d)")
        # the same account by Steam's 32-bit id: Steam\userdata\<id> and
        # SteamID3 ("[U:1:<id>]")
        self._steam_folder = re.compile(r"(?i)(userdata[\\/]+)\d{3,}(?!\d)")
        self._steam3 = re.compile(r"\[U:1:\d+\]")
        # any account's folder, not only this one's: another Windows account,
        # Wine's prefix (drive_c/users/<name>), and on Linux and Proton the
        # home folder (/home/<name>, Z:\home\<name>) and removable drives
        # (/run/media/<name>), whose name is the Linux account's
        self._any_user = re.compile(
            r"(?i)([\\/]Users[\\/]+)(?!(?:Public|Default|Default User|All Users|<user>)"
            r"(?:[\\/\"'\s]|$))[^\\/\"'<>\r\n]+"
        )
        self._home = re.compile(
            r"(?im)((?:^|(?<=[\s\"'=(,;]))(?:[A-Za-z]:)?[\\/]"
            r"(?:home|run[\\/]+media|media)[\\/]+)(?!<user>)[^\\/\"'<>\s]+"
        )

    def __call__(self, text: str) -> str:
        for pattern, replacement in self._secrets:
            text = pattern.sub(replacement, text)
        text = self._email.sub("<email>", text)
        text = self._steam.sub("<steamid>", text)
        text = self._steam_folder.sub(r"\1<steamid>", text)
        text = self._steam3.sub("[U:1:<steamid>]", text)
        for user in self._users:
            # file:/// links spell "Jane Doe" as "Jane%20Doe"
            encoded = quote(user)
            if encoded != user:
                text = re.sub(r"(?i)(?<![A-Za-z0-9_])" + re.escape(encoded)
                              + r"(?![A-Za-z0-9_])", "%USERNAME%", text)
            name = re.escape(user)
            # C:\Users\<name> and /Users/<name>, as the task's paths say
            text = re.sub(r"(?i)([\\/]Users[\\/]+)" + name + r"(?![A-Za-z0-9_])",
                          r"\1<user>", text)
            text = re.sub(r"(?i)(?<![A-Za-z0-9_])" + name + r"(?![A-Za-z0-9_])",
                          "%USERNAME%", text)
        text = self._any_user.sub(r"\1<user>", text)
        text = self._home.sub(r"\1<user>", text)
        for computer in self._computers:
            text = re.sub(r"(?i)(?<![A-Za-z0-9_%])" + re.escape(computer)
                          + r"(?![A-Za-z0-9_%])", "<pc>", text)
        return text


class _ReportPreview(QDialog):
    """Shows every file of the report as it will be saved or copied."""

    def __init__(self, parent, files: list[tuple[str, str]], save):
        super().__init__(parent)
        self.setObjectName("MO2RevampedReportPreview")
        self.setWindowTitle(_tr("Create bug report"))
        self.setWindowFlag(Qt.WindowType.WindowContextHelpButtonHint, False)
        self.setMinimumSize(820, 540)
        self.resize(980, 660)
        self._files = files

        layout = QVBoxLayout(self)
        layout.setContentsMargins(16, 16, 16, 12)
        layout.setSpacing(10)
        heading = QLabel(_tr("This is exactly what the report will share"), self)
        heading.setProperty("wizardPageTitle", True)
        layout.addWidget(heading)
        intro = QLabel(
            ("Se filtran enlaces y credenciales conocidos. Pueden quedar rutas, "
             "datos privados o credenciales. Revisa cada archivo antes de compartirlo."
             if QtCore.QLocale().language() == QtCore.QLocale.Language.Spanish else
             _tr("Known links and credentials are filtered. Logs may still contain "
                 "private paths or credentials. Review each file before sharing.")),
            self,
        )
        intro.setProperty("wizardPageText", True)
        intro.setWordWrap(True)
        layout.addWidget(intro)

        body = QHBoxLayout()
        body.setSpacing(12)
        self._list = QListWidget(self)
        self._list.setObjectName("mo2RevampedReportFiles")
        self._list.setAccessibleName(_tr("Files in the report"))
        self._list.setFixedWidth(240)
        for name, text in files:
            item = QListWidgetItem(name, self._list)
            item.setToolTip(_tr("{lines} lines").format(lines=text.count("\n")))
        body.addWidget(self._list)
        self._text = QPlainTextEdit(self)
        self._text.setObjectName("mo2RevampedReportText")
        self._text.setReadOnly(True)
        self._text.setLineWrapMode(QPlainTextEdit.LineWrapMode.NoWrap)
        self._text.setFont(QFontDatabase.systemFont(QFontDatabase.SystemFont.FixedFont))
        self._text.setAccessibleName(_tr("Contents of the selected file"))
        body.addWidget(self._text, 1)
        layout.addLayout(body, 1)
        self._list.currentRowChanged.connect(self._show_file)
        # screen readers select a file without moving the current row
        self._list.itemSelectionChanged.connect(
            lambda: self._show_file(self._list.row(self._list.selectedItems()[0]))
            if self._list.selectedItems() else None
        )
        self._list.setCurrentRow(0)

        buttons = QDialogButtonBox(self)
        save_button = buttons.addButton(_tr("Save ZIP…"), QDialogButtonBox.ButtonRole.AcceptRole)
        save_button.setObjectName("mo2RevampedReportSaveZipButton")
        save_button.setToolTip(_tr("Save every file of the list in a ZIP to attach to your report."))
        self._copy_button = buttons.addButton(
            _tr("Copy summary"), QDialogButtonBox.ButtonRole.ActionRole
        )
        self._copy_button.setObjectName("mo2RevampedReportCopyButton")
        self._copy_button.setToolTip(
            _tr("Copy report.txt, to paste it in an issue or a post.")
        )
        close_button = buttons.addButton(_tr("Close"), QDialogButtonBox.ButtonRole.RejectRole)
        close_button.setObjectName("mo2RevampedReportCloseButton")
        save_button.setDefault(True)
        save_button.clicked.connect(lambda _checked=False: save(self) and self.accept())
        self._copy_button.clicked.connect(self._copy_summary)
        close_button.clicked.connect(self.reject)
        layout.addWidget(buttons)

    def _show_file(self, row: int) -> None:
        if 0 <= row < len(self._files):
            self._text.setPlainText(self._files[row][1])

    def _copy_summary(self) -> None:
        QApplication.clipboard().setText(self._files[0][1])
        idle = _tr("Copy summary")
        self._copy_button.setText(_tr("Copied"))

        def restore() -> None:
            try:
                self._copy_button.setText(idle)
            except RuntimeError:
                pass  # the preview was closed meanwhile

        QtCore.QTimer.singleShot(2000, restore)


def createPlugin() -> Mo2RevampedInfo:
    return Mo2RevampedInfo()
