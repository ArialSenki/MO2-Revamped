"""BG3 Tools > Load Order: the load order the game will get, one module per
row with what's wrong with it, and a button that moves the mods others need
above them in MO2's list (only when the user asks). A second tab lists the
pak conflicts: the files two mods' paks both hold and which one wins."""

from __future__ import annotations

import html

import mobase
from PyQt6 import sip
from PyQt6.QtCore import Qt
from PyQt6.QtWidgets import (
    QDialog,
    QDialogButtonBox,
    QHeaderView,
    QLabel,
    QMessageBox,
    QApplication,
    QLineEdit,
    QPushButton,
    QSplitter,
    QTabWidget,
    QTableWidget,
    QTableWidgetItem,
    QVBoxLayout,
    QWidget,
)

from ..conflicts import PakConflicts, conflicts_of, paks_now
from ..loadorder import Worker, _mod_label, fix_order
from ..paks import version64_text
from ..util import tr


def rows(plan) -> list[tuple[str, str, str, str]]:
    """(module, mod, version, notes) for each module, in load order."""
    notes: dict[str, list[str]] = {}

    def note(label: str, text: str) -> None:
        notes.setdefault(label, []).append(text)

    for mod, dep in plan.missing:
        note(mod, tr("needs {0}, which isn't active").replace("{0}", dep))
    for mod, dep, _ in plan.late:
        note(mod, tr("loads before {0}, which it needs").replace("{0}", dep))
    for mod, dep, _ in plan.reordered:
        note(mod, tr("{0} moved before it (it needs it)").replace("{0}", dep))
    for mod, why in plan.outdated:
        note(mod, tr("made for an earlier game version (needs {0})").replace("{0}", why))
    for mod, dep, need, have in plan.older:
        note(mod, tr("needs {0} {1}, found {2}").replace("{0}", dep).replace("{1}", need).replace("{2}", have))
    for mod, other in plan.conflicts:
        note(mod, tr("conflicts with {0}").replace("{0}", other))
    needs_se = set(plan.needs_se)
    out = []
    for module in plan.base:
        out.append((module.get("name", ""), tr("the game"), version64_text(int(module.get("version64") or 0)), ""))
    for module in plan.modules:
        label = _mod_label(module)
        extra = list(notes.get(label, []))
        if module.get("mod") in needs_se:
            extra.append(tr("needs the Script Extender"))
        out.append(
            (
                module.get("name", ""),
                module.get("mod", ""),
                version64_text(int(module.get("version64") or 0)),
                "; ".join(extra),
            )
        )
    for module in plan.external:
        out.append(
            (module.get("name", ""), tr("outside MO2"), version64_text(int(module.get("version64") or 0)), "")
        )
    return out


class LoadOrderDialog(QDialog):
    def __init__(self, game, organizer: mobase.IOrganizer, parent=None):
        super().__init__(parent)
        self._game, self._organizer = game, organizer
        self.setWindowTitle(tr("Baldur's Gate 3 load order"))
        self.resize(900, 600)
        layout = QVBoxLayout(self)
        self._summary = QLabel()
        self._summary.setWordWrap(True)
        self._tabs = QTabWidget()
        layout.addWidget(self._tabs)
        order_tab = QWidget()
        order_layout = QVBoxLayout(order_tab)
        order_layout.addWidget(self._summary)
        self._table = QTableWidget(0, 4)
        self._table.setHorizontalHeaderLabels([tr("Module"), tr("Mod"), tr("Version"), tr("Problems")])
        self._table.setEditTriggers(QTableWidget.EditTrigger.NoEditTriggers)
        self._table.setSelectionBehavior(QTableWidget.SelectionBehavior.SelectRows)
        header = self._table.horizontalHeader()
        header.setSectionResizeMode(3, QHeaderView.ResizeMode.Stretch)
        order_layout.addWidget(self._table)
        self._tabs.addTab(order_tab, tr("Load order"))
        self._conflicts_tab = ConflictsTab(game)
        self._tabs.addTab(self._conflicts_tab, tr("Pak conflicts"))
        self._tabs.currentChanged.connect(self._tab_changed)
        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Close)
        self._fix = QPushButton(tr("Move needed mods up"))
        self._fix.setToolTip(
            tr(
                "The game already gets each mod after the mods it needs. This also moves "
                "each mod that others need just above them in MO2's mod list, so the list "
                "shows the order the game uses."
            )
        )
        buttons.addButton(self._fix, QDialogButtonBox.ButtonRole.ActionRole)
        self._fix.clicked.connect(self._move_up)
        buttons.rejected.connect(self.reject)
        layout.addWidget(buttons)
        self._refresh()

    def _refresh(self) -> None:
        launch = self._game.launch()
        self._plan = launch.quick_plan()
        reading = launch.read_in_background()
        plan = self._plan
        if plan is None:
            self._summary.setText(tr("The load order couldn't be worked out; see MO2's log."))
            self._fix.setEnabled(False)
            return
        data = rows(plan)
        self._table.setRowCount(len(data))
        for r, values in enumerate(data):
            for c, value in enumerate(values):
                item = QTableWidgetItem(value)
                if c == 3 and value:
                    item.setForeground(Qt.GlobalColor.darkYellow)
                self._table.setItem(r, c, item)
        self._table.resizeColumnsToContents()
        problems = sum(1 for row in data if row[3])
        text = tr("{0} modules in the order the game loads them (top first); {1} with problems.")
        text = text.replace("{0}", str(len(data))).replace("{1}", str(problems))
        if reading:
            text += " " + tr("Some new paks are still being read: open this again in a moment.")
        self._summary.setText(text)
        self._fix.setEnabled(bool(plan.late_mods))

    def _tab_changed(self, index: int) -> None:
        if self._tabs.widget(index) is self._conflicts_tab:
            self._conflicts_tab.load()

    def _move_up(self) -> None:
        pairs = list(self._plan.late_mods)
        lines = "".join(
            f"<br>• {html.escape(dep)} → {html.escape(tr('above'))} {html.escape(mod)}" for mod, dep in pairs[:15]
        )
        answer = QMessageBox.question(
            self,
            tr("Move needed mods up"),
            tr("These mods will move up in the mod list, each just above the mod that needs it:")
            + lines,
        )
        if answer != QMessageBox.StandardButton.Yes:
            return
        mod_list = self._organizer.modList()
        fix_order(pairs, mod_list.priority, mod_list.setPriority)
        self._refresh()


def mod_rows(conflicts: PakConflicts) -> list[tuple[str, str, str]]:
    """(mod, the mods it wins over, the mods that win over it), with the
    number of files, for each mod with a pak conflict."""
    mods = sorted(set(conflicts.wins) | set(conflicts.loses), key=str.casefold)
    out = []
    for mod in mods:
        wins, loses = conflicts.of_mod(mod)
        out.append(
            (
                mod,
                ", ".join(f"{m} ({n})" for m, n in sorted(wins.items(), key=lambda i: i[0].casefold())),
                ", ".join(f"{m} ({n})" for m, n in sorted(loses.items(), key=lambda i: i[0].casefold())),
            )
        )
    return out


class ConflictsTab(QWidget):
    """The mods whose paks hold the same files (top) and the files (bottom);
    choosing a mod shows only its files. Worked out the first time it's
    shown."""

    def __init__(self, game, parent=None):
        super().__init__(parent)
        self._game = game
        self._conflicts: PakConflicts | None = None
        self._loading = False
        self._rows: list[tuple[str, str, list[str]]] = []
        layout = QVBoxLayout(self)
        self._summary = QLabel(tr("Open this tab to look for pak conflicts."))
        self._summary.setWordWrap(True)
        layout.addWidget(self._summary)
        splitter = QSplitter(Qt.Orientation.Vertical)
        self._mods = QTableWidget(0, 3)
        self._mods.setHorizontalHeaderLabels([tr("Mod"), tr("Wins over"), tr("Loses to")])
        self._files = QTableWidget(0, 3)
        self._files.setHorizontalHeaderLabels([tr("File in the pak"), tr("Used from"), tr("Also in")])
        for table in (self._mods, self._files):
            table.setEditTriggers(QTableWidget.EditTrigger.NoEditTriggers)
            table.setSelectionBehavior(QTableWidget.SelectionBehavior.SelectRows)
            table.horizontalHeader().setStretchLastSection(True)
            splitter.addWidget(table)
        self._mods.itemSelectionChanged.connect(self._show_files)
        self._filter = QLineEdit()
        self._filter.setPlaceholderText(tr("Filter the files"))
        self._filter.textChanged.connect(self._show_files)
        layout.addWidget(self._filter)
        layout.addWidget(splitter)

    def load(self) -> None:
        if self._conflicts is not None or self._loading:
            return
        self._loading = True
        try:
            self._load()
        finally:
            self._loading = False

    def _load(self) -> None:
        # in a worker thread: the first look reads every pak's index (a few
        # seconds for a few hundred), and the window keeps painting
        self._summary.setText(tr("Reading the paks' file lists..."))
        QApplication.setOverrideCursor(Qt.CursorShape.WaitCursor)
        try:
            # MO2's mod list here, on the interface's thread; only the paks
            # are read in the worker
            paks = paks_now(self._game)
            if paks is not None:
                cache = self._game.pak_file_lists()
                worker = Worker(lambda: conflicts_of(paks, cache))
                worker.start()
                while worker.is_alive():
                    worker.join(0.02)
                    QApplication.processEvents()
                self._conflicts = worker.result
        finally:
            QApplication.restoreOverrideCursor()
        if sip.isdeleted(self):
            return  # the window was closed meanwhile
        if self._conflicts is None:
            self._summary.setText(tr("The pak conflicts couldn't be worked out; see MO2's log."))
            return
        self._rows = self._conflicts.rows()
        mods = mod_rows(self._conflicts)
        self._mods.setRowCount(len(mods))
        for r, values in enumerate(mods):
            for c, value in enumerate(values):
                self._mods.setItem(r, c, QTableWidgetItem(value))
        self._mods.resizeColumnToContents(0)
        text = tr(
            "{0} files are in the paks of more than one mod, in {1} mods. The mod that "
            "loads last wins: the load order's modules in their order, then the paks "
            "without a module (overrides) by file name. With archive parsing on "
            "(Settings > Workarounds), the mod list's conflict flags and each mod's "
            "Conflicts tab show them too."
        )
        text = text.replace("{0}", str(len(self._rows))).replace("{1}", str(len(mods)))
        if self._conflicts.unread:
            text += " " + tr("{0} paks couldn't be read and aren't counted.").replace(
                "{0}", str(len(self._conflicts.unread))
            )
        self._summary.setText(text)
        self._show_files()

    def _show_files(self) -> None:
        selected = {self._mods.item(i.row(), 0).text() for i in self._mods.selectionModel().selectedRows()}
        needle = self._filter.text().strip().casefold()
        shown = [
            row
            for row in self._rows
            if (not selected or row[1] in selected or selected & set(row[2]))
            and (not needle or needle in row[0])
        ]
        limit = 5000
        self._files.setRowCount(min(len(shown), limit))
        for r, (path, winner, others) in enumerate(shown[:limit]):
            self._files.setItem(r, 0, QTableWidgetItem(path))
            self._files.setItem(r, 1, QTableWidgetItem(winner))
            self._files.setItem(r, 2, QTableWidgetItem(", ".join(others)))
