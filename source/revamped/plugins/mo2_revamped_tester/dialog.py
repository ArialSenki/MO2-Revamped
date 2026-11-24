"""The Help test MO2 Revamped window: the test session's switch, the
checklist of each game, every game at a glance, the problems seen and the
test report. Laid out like MO2's Settings window (pages on the left, cards
of rows on the right, scrolling at the window's edge)."""

from __future__ import annotations

from datetime import datetime

from PyQt6.QtCore import QCoreApplication, QEvent, QTimer, QUrl, Qt
from PyQt6.QtGui import QColor, QDesktopServices
from PyQt6.QtWidgets import (
    QApplication,
    QCheckBox,
    QComboBox,
    QDialog,
    QFrame,
    QHBoxLayout,
    QLabel,
    QListWidgetItem,
    QMessageBox,
    QPushButton,
    QScrollArea,
    QStackedWidget,
    QVBoxLayout,
    QWidget,
)

from . import checklist, report

try:
    import revamped_fluent as fluent
except ImportError:  # pragma: no cover - MO2 always ships it
    fluent = None

_TR_CONTEXT = "Mo2RevampedTester"


def tr(text: str) -> str:
    return QCoreApplication.translate(_TR_CONTEXT, text)


GLYPH_SESSION = 0xE9D9
GLYPH_CHECKLIST = 0xE73E
GLYPH_GAMES = 0xE7FC
GLYPH_PROBLEMS = 0xE7BA
GLYPH_REPORT = 0xE8A5
GLYPH_FOLDER = 0xE8B7
GLYPH_INFO = 0xE946
GLYPH_PRIVACY = 0xE72E
GLYPH_COPY = 0xE8C8
GLYPH_DELETE = 0xE74D
GLYPH_PLAY = 0xE768

STATUS_GLYPHS = {
    checklist.PASSED: 0xE73E,
    checklist.FAILED: 0xEA39,
    checklist.MIXED: 0xE7BA,
    checklist.WARNING: 0xE7BA,
    checklist.NEVER: 0xE739,
}


def _dark() -> bool:
    app = QApplication.instance()
    return app is not None and app.palette().window().color().lightness() < 128


def status_color(status: str) -> QColor | None:
    # Windows 11's success, caution and critical tones for the theme
    dark = _dark()
    return {
        checklist.PASSED: QColor("#6CCB5F" if dark else "#0F7B0F"),
        checklist.FAILED: QColor("#FF99A4" if dark else "#C42B1C"),
        checklist.MIXED: QColor("#FCE100" if dark else "#9D5D00"),
        checklist.WARNING: QColor("#FCE100" if dark else "#9D5D00"),
    }.get(status)


def status_text(result: checklist.ItemResult) -> str:
    if result.status == checklist.NEVER:
        return tr("Not tried")
    if result.status == checklist.PASSED:
        return tr("Passed ({n})").format(n=result.ok)
    if result.status == checklist.FAILED:
        return tr("Failed ({n})").format(n=result.failed)
    if result.status == checklist.WARNING:
        return tr("Warning ({n})").format(n=result.warning)
    return tr("Passed {ok}, problems {bad}").format(ok=result.ok,
                                                   bad=result.failed + result.warning)


class TesterDialog(QDialog):
    def __init__(self, parent, plugin):
        super().__init__(parent)
        self._plugin = plugin
        self.setObjectName("MO2RevampedTesterDialog")
        self.setWindowTitle(tr("Help test MO2 Revamped"))
        self.setWindowFlag(Qt.WindowType.WindowContextHelpButtonHint, False)
        self.setMinimumSize(860, 580)
        self.resize(1000, 680)
        self._events: list[dict] = []
        self._game = plugin.recorder.game() or checklist.GAMES[0].short

        # no right margin: the pages scroll at the window's edge
        layout = QVBoxLayout(self)
        layout.setContentsMargins(16, 16, 0, 12)
        layout.setSpacing(12)
        body = QHBoxLayout()
        body.setSpacing(16)

        side = QVBoxLayout()
        side.setSpacing(8)
        self._session_card = QFrame(self)
        self._session_card.setProperty("fluentCard", True)
        self._session_card.setFixedWidth(232)
        session_layout = QVBoxLayout(self._session_card)
        session_layout.setContentsMargins(14, 14, 14, 12)
        session_layout.setSpacing(4)
        heading = QLabel(tr("Test session"), self._session_card)
        heading.setObjectName("instanceDetailName")
        session_layout.addWidget(heading)
        self._session_state = QLabel(self._session_card)
        self._session_state.setObjectName("instanceDetailCaption")
        self._session_state.setWordWrap(True)
        session_layout.addWidget(self._session_state)
        side.addWidget(self._session_card)

        self._nav = fluent.navigation_list(self) if fluent else None
        self._nav.setAccessibleName(tr("Pages"))
        side.addWidget(self._nav, 1)
        body.addLayout(side)

        column = QVBoxLayout()
        column.setSpacing(4)
        self._page_title = QLabel(self)
        self._page_title.setProperty("wizardPageTitle", True)
        self._page_text = QLabel(self)
        self._page_text.setProperty("wizardPageText", True)
        self._page_text.setWordWrap(True)
        self._page_text.setContentsMargins(0, 0, 16, 0)
        self._page_text.setAlignment(Qt.AlignmentFlag.AlignLeft | Qt.AlignmentFlag.AlignTop)
        self._page_text.setMinimumHeight(2 * self._page_text.fontMetrics().lineSpacing())
        column.addWidget(self._page_title)
        column.addWidget(self._page_text)
        column.addSpacing(8)
        self._pages = QStackedWidget(self)
        column.addWidget(self._pages, 1)
        body.addLayout(column, 1)
        layout.addLayout(body, 1)

        footer = QHBoxLayout()
        footer.setContentsMargins(0, 0, 16, 0)
        footer.addStretch(1)
        close = QPushButton(tr("Close"), self)
        close.setObjectName("mo2RevampedTesterCloseButton")
        close.clicked.connect(self.accept)
        footer.addWidget(close)
        layout.addLayout(footer)

        self._page_texts: list[tuple[str, str]] = []
        self._session_page = self._add_page(
            GLYPH_SESSION, tr("Test session"), tr("Help test MO2 Revamped"),
            tr("Many games and features have not been tried by hand yet. With a test "
               "session on, MO2 notes what you use and whether it worked, so you can "
               "send a report that shows what to fix."))
        self._checklist_page = self._add_page(
            GLYPH_CHECKLIST, tr("Checklist"), tr("Checklist"),
            tr("What has been tried in each game, and what to try next. It fills in as "
               "you use MO2 with a test session on."))
        self._games_page = self._add_page(
            GLYPH_GAMES, tr("All games"), tr("All games"),
            tr("The games MO2 Revamped supports. The ones nobody has tried by hand yet "
               "are marked: a test of any of them helps most."))
        self._problems_page = self._add_page(
            GLYPH_PROBLEMS, tr("Problems"), tr("Problems"),
            tr("The failures, warnings and errors MO2 noted, the newest first."))
        self._report_page = self._add_page(
            GLYPH_REPORT, tr("Report"), tr("Test report"),
            tr("A ZIP with the events, the checklist and MO2's logs, anonymized. You see "
               "every file before it is saved, and nothing is sent: you choose where to "
               "share it."))
        self._nav.currentRowChanged.connect(self._show_page)
        # screen readers select a page without moving the current row
        self._nav.itemSelectionChanged.connect(self._selection_changed)
        self._nav.setCurrentRow(0)
        self.refresh()

    # --- building blocks -------------------------------------------------

    def _add_page(self, glyph: int, name: str, heading: str, subtitle: str) -> QVBoxLayout:
        scroll = QScrollArea(self._pages)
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
        self._pages.addWidget(scroll)
        item = QListWidgetItem(name, self._nav)
        item.setData(Qt.ItemDataRole.UserRole, chr(glyph))
        self._page_texts.append((heading, subtitle))
        return content_layout

    def _selection_changed(self) -> None:
        selected = self._nav.selectedItems()
        if selected:
            row = self._nav.row(selected[0])
            if row != self._nav.currentRow():
                self._nav.setCurrentRow(row)

    def _show_page(self, row: int) -> None:
        if 0 <= row < len(self._page_texts):
            self._pages.setCurrentIndex(row)
            self._page_title.setText(self._page_texts[row][0])
            self._page_text.setText(self._page_texts[row][1])
            self.refresh()

    @staticmethod
    def _clear(layout) -> None:
        while layout.count():
            item = layout.takeAt(0)
            widget = item.widget()
            if widget is not None:
                widget.hide()
                widget.deleteLater()
            elif item.layout() is not None:
                TesterDialog._clear(item.layout())

    @staticmethod
    def _card(page: QVBoxLayout, title: str = "") -> QFrame:
        card = fluent.card(title)
        page.addWidget(card)
        return card

    @staticmethod
    def _row(card: QFrame, glyph: int, title: str, description: str = "",
             widgets: tuple = (), color: QColor | None = None):
        row = fluent.SettingRow(card, glyph, title, description, widgets)
        if color is not None and hasattr(fluent, "set_glyph"):
            glyph_label = row.findChild(QLabel, "instanceRowGlyph")
            if glyph_label is not None:
                fluent.set_glyph(glyph_label, glyph, color)
        row.title.setTextFormat(Qt.TextFormat.PlainText)
        row.description.setTextFormat(Qt.TextFormat.PlainText)
        return row

    @staticmethod
    def _note(page: QVBoxLayout, text: str) -> None:
        label = fluent.note(text)
        label.setTextFormat(Qt.TextFormat.PlainText)
        page.addWidget(label)

    # --- refresh ---------------------------------------------------------

    def event(self, event) -> bool:
        # what happened in MO2 while the window was in the background
        if event.type() == QEvent.Type.WindowActivate:
            QTimer.singleShot(0, self.refresh)
        return super().event(event)

    def refresh(self) -> None:
        self._events = self._plugin.log.read()
        active = self._plugin.log.active()
        self._session_state.setText(
            (tr("On: MO2 is noting what you use.") if active
             else tr("Off. Turn it on in Test session."))
            + "\n" + tr("{n} events recorded").format(n=len(self._events)))
        page = self._pages.currentIndex()
        builders = [self._build_session, self._build_checklist, self._build_games,
                    self._build_problems, self._build_report]
        if 0 <= page < len(builders):
            # the page's scroll position stays across a refresh
            scroll = self._pages.currentWidget()
            value = scroll.verticalScrollBar().value() if scroll else 0
            builders[page]()
            if scroll:
                QTimer.singleShot(0, lambda: scroll.verticalScrollBar().setValue(value))

    # --- pages -----------------------------------------------------------

    def _build_session(self) -> None:
        page = self._session_page
        self._clear(page)
        switch_card = self._card(page)
        switch = QCheckBox()
        switch.setObjectName("mo2RevampedTesterSwitch")
        switch.setChecked(self._plugin.log.active())
        self._row(switch_card, GLYPH_PLAY, tr("Record a test session"),
                  tr("For every instance of this MO2. It stays on after a restart until you "
                     "turn it off; turn it off when you are done testing."),
                  (switch,))
        switch.toggled.connect(self._set_session)

        what = self._card(page, tr("What MO2 notes"))
        self._row(what, GLYPH_CHECKLIST, tr("The features you use and how they went"),
                  tr("New instances and the game found, mod installs (the installer, the "
                     "result, how long), enabling and moving mods and plugins, the file "
                     "refresh, LOOT, archive invalidation, script extenders, Root folders, "
                     "programs and the game started (exit code, run time, crashes), saves, "
                     "downloads, collections, Wabbajack lists, merges and theme changes."))
        self._row(what, GLYPH_PROBLEMS, tr("The problems"),
                  tr("Warnings and errors MO2 showed you, errors in its log and errors of "
                     "Python plugins."))
        privacy = self._card(page, tr("Privacy"))
        self._row(privacy, GLYPH_PRIVACY, tr("Nothing is sent"),
                  tr("The events stay on this PC. MO2 never uploads them: the report is a "
                     "ZIP you save and share yourself, if you want."))
        self._row(privacy, GLYPH_INFO, tr("What the events hold"),
                  tr("Feature names, results, times, and short details such as a mod's or "
                     "an archive's name. No files of your mods, no saves, no passwords or "
                     "keys. The report also takes out your user name, PC name, e-mail "
                     "addresses and Nexus keys."))
        directory = self._plugin.log.directory
        folder_button = fluent.content_button(tr("Open folder"), GLYPH_FOLDER)
        folder_button.setEnabled(directory is not None)
        folder_button.clicked.connect(lambda _c=False: self._open_folder())
        clear_button = fluent.content_button(tr("Clear…"), GLYPH_DELETE)
        clear_button.setObjectName("mo2RevampedTesterClearButton")
        clear_button.setEnabled(bool(self._events))
        clear_button.clicked.connect(lambda _c=False: self._clear_events())
        self._row(privacy, GLYPH_FOLDER, tr("Where they are kept"),
                  str(directory) if directory else tr("Not available"),
                  (folder_button, clear_button))
        page.addStretch(1)

    def _build_checklist(self) -> None:
        page = self._checklist_page
        self._clear(page)
        top = self._card(page)
        combo = QComboBox()
        combo.setObjectName("mo2RevampedTesterGame")
        current = checklist.find_game(self._game)
        games = list(checklist.GAMES)
        if current is None:
            games.insert(0, checklist.Game(self._game, self._game, checklist.OTHER))
        for game in games:
            label = game.name + ("  ·  " + tr("needs testers") if game.needs_testers else "")
            combo.addItem(label, game.short)
            if game.short.casefold() == self._game.casefold():
                combo.setCurrentIndex(combo.count() - 1)
        combo.currentIndexChanged.connect(
            lambda _i: self._pick_game(combo.currentData()))
        managed = self._plugin.recorder.game()
        self._row(top, GLYPH_GAMES, tr("Game"),
                  tr("The checklist of the instance that is open fills in as you use it."
                     if managed.casefold() == self._game.casefold()
                     else "Open an instance of this game to test it."),
                  (combo,))
        game = checklist.find_game(self._game)
        if game is not None and game.note:
            self._note(page, tr(game.note))

        results = checklist.checklist_for(self._game, self._events)
        required = [r for r in results if not r.item.optional]
        done = sum(1 for r in required if r.status in (checklist.PASSED, checklist.MIXED))
        checks = self._card(page, tr("{done} of {total} checks done").format(
            done=done, total=len(required)))
        for r in results:
            title = tr(r.item.title) + (" " + tr("(optional)") if r.item.optional else "")
            description = tr(r.item.step)
            if r.last_problem:
                description += "\n" + tr("Last problem: {text}").format(text=r.last_problem)
            state = QLabel(status_text(r))
            state.setObjectName("fluentSettingDescription")
            self._row(checks, STATUS_GLYPHS[r.status], title, description, (state,),
                      status_color(r.status))

        steps = checklist.next_steps(self._game, self._events)
        if steps:
            next_card = self._card(page, tr("Try next"))
            for number, item in enumerate(steps, 1):
                self._row(next_card, GLYPH_PLAY, f"{number}. {tr(item.title)}", tr(item.step))

        general = self._card(page, tr("For every game"))
        for r in checklist.general_checklist(self._events):
            state = QLabel(status_text(r))
            state.setObjectName("fluentSettingDescription")
            self._row(general, STATUS_GLYPHS[r.status], tr(r.item.title), tr(r.item.step),
                      (state,), status_color(r.status))
        page.addStretch(1)

    def _pick_game(self, short) -> None:
        if short and short != self._game:
            self._game = str(short)
            QTimer.singleShot(0, self.refresh)

    def _build_games(self) -> None:
        page = self._games_page
        self._clear(page)
        card = self._card(page)
        for summary in checklist.overview(self._events):
            if not summary.tried:
                description = tr("Not tried yet")
                status = checklist.NEVER
            else:
                description = tr("{done} of {total} checks done").format(
                    done=summary.done, total=summary.total)
                if summary.failed:
                    description += ", " + tr("{n} with problems").format(n=summary.failed)
                status = (checklist.MIXED if summary.failed
                          else checklist.PASSED if summary.done == summary.total
                          else checklist.WARNING)
            title = summary.game.name
            if summary.game.needs_testers:
                title += "  ·  " + tr("needs testers")
            button = fluent.content_button(tr("Checklist"))
            button.setAccessibleName(tr("Checklist of {game}").format(game=summary.game.name))
            button.clicked.connect(
                lambda _c=False, short=summary.game.short: self._open_checklist(short))
            color = status_color(status) if status != checklist.WARNING else None
            self._row(card, STATUS_GLYPHS[status] if status != checklist.WARNING else GLYPH_GAMES,
                      title, description, (button,), color)
        self._note(page, tr("Running MO2 on Linux with Wine or Proton? A report from there "
                            "helps too: the report notes it."))
        page.addStretch(1)

    def _open_checklist(self, short: str) -> None:
        self._game = short
        self._nav.setCurrentRow(1)

    def _build_problems(self) -> None:
        page = self._problems_page
        self._clear(page)
        found = checklist.problems(self._events, 100)
        if not found:
            self._note(page, tr("No problems recorded."))
            page.addStretch(1)
            return
        card = self._card(page)
        for event in found:
            game = checklist.find_game(event.get("game", ""))
            where = game.name if game else (event.get("game") or tr("General"))
            status = checklist.FAILED if event.get("result") == "failed" else checklist.WARNING
            when = event.get("time", "")
            try:
                when = datetime.fromisoformat(when.replace("Z", "+00:00")).astimezone().strftime(
                    "%Y-%m-%d %H:%M")
            except ValueError:
                pass
            self._row(card, STATUS_GLYPHS[status],
                      f"{where}  ·  {tr(checklist.feature_name(event.get('feature', '')))}",
                      f"{when}  {event.get('detail', '')}", (), status_color(status))
        page.addStretch(1)

    def _build_report(self) -> None:
        page = self._report_page
        self._clear(page)
        card = self._card(page, tr("What the report holds"))
        self._row(card, GLYPH_CHECKLIST, tr("Your test"),
                  tr("A short summary to paste, the checklist of each game tried, and every "
                     "event recorded."))
        self._row(card, GLYPH_INFO, tr("MO2 and this PC"),
                  tr("The bug report's summary and logs (MO2, USVFS, the Elden Ring bridge), "
                     "the versions of MO2 and its plugins, Windows or Wine and Proton, the "
                     "game's version and store, the instance's settings and the profile's "
                     "mod and plugin lists."))
        self._row(card, GLYPH_PRIVACY, tr("Anonymized"),
                  tr("Your user names (Windows, Linux, Steam), the PC name, e-mail "
                     "addresses, Nexus keys and tokens are replaced. Mods' files, saves and "
                     "crash dumps are not included."))
        actions = self._card(page)
        create = QPushButton(tr("Create test report…"))
        create.setObjectName("mo2RevampedTesterReportButton")
        create.setProperty("fluentPrimary", True)
        create.setAutoDefault(False)
        create.clicked.connect(lambda _c=False: self._create_report())
        self._row(actions, GLYPH_REPORT, tr("Create test report"),
                  tr("Shows every file first; then saves the ZIP where you choose."),
                  (create,))
        copy = fluent.content_button(tr("Copy text"), GLYPH_COPY)
        copy.setObjectName("mo2RevampedTesterCopyButton")
        copy.clicked.connect(lambda _c=False: self._copy_text(copy))
        self._row(actions, GLYPH_COPY, tr("Text for Nexus Mods or GitHub"),
                  tr("A few lines with what you tested and the problems, to paste in a post "
                     "or an issue and attach the ZIP to."),
                  (copy,))
        page.addStretch(1)

    # --- actions ---------------------------------------------------------

    def _set_session(self, on: bool) -> None:
        self._plugin.set_session(on)
        QTimer.singleShot(0, self.refresh)

    def _open_folder(self) -> None:
        directory = self._plugin.log.directory
        if directory is None:
            return
        directory.mkdir(parents=True, exist_ok=True)
        QDesktopServices.openUrl(QUrl.fromLocalFile(str(directory)))

    def _clear_events(self) -> None:
        answer = QMessageBox.question(
            self, tr("Clear test data"),
            tr("Delete the {n} events recorded? The checklist starts again from "
               "nothing. This can't be undone.").format(n=len(self._events)))
        if answer == QMessageBox.StandardButton.Yes:
            self._plugin.log.clear()
            self.refresh()

    def _copy_text(self, button: QPushButton) -> None:
        import mo2_revamped_info

        facts = report.environment(self._plugin.info())
        text = mo2_revamped_info._Redactor()(checklist.paste_text(self._events, facts))
        QApplication.clipboard().setText(text)
        idle = button.text()
        button.setText(tr("Copied"))

        def restore() -> None:
            try:
                button.setText(idle)
            except RuntimeError:
                pass  # the page was rebuilt meanwhile

        QTimer.singleShot(2000, restore)

    def _create_report(self) -> None:
        import mo2_revamped_info

        info = self._plugin.info()
        QApplication.setOverrideCursor(Qt.CursorShape.WaitCursor)
        try:
            files = report.build(info, self._plugin.organizer, self._events,
                                 report.environment(info))
        except Exception as error:
            QApplication.restoreOverrideCursor()
            info._report_failed(self, error, None)
            return
        QApplication.restoreOverrideCursor()
        preview = mo2_revamped_info._ReportPreview(
            self, files,
            lambda dialog: info._save_report(dialog, files, "MO2-Revamped-Test-Report-"))
        preview.setObjectName("MO2RevampedTesterReportPreview")
        preview.setWindowTitle(tr("Create test report"))
        copy = preview.findChild(QPushButton, "mo2RevampedReportCopyButton")
        if copy is not None:
            copy.setToolTip(tr("Copy the summary, to paste it in a post or an issue."))
        preview.exec()
