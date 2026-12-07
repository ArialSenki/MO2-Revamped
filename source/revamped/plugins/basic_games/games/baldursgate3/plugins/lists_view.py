"""BG3 Tools > Import BG3 Mod Manager Load Order, Export Shared Profile and
Import Shared Profile: the steps (ListsFlow) and their windows (QtUI).

The steps talk to the user only through the `ui` object, so the tests run
them with a fake one and no window opens."""

from __future__ import annotations

import html
from pathlib import Path
from typing import Any, Callable

from .. import lists, modio_mods, shared_profile
from ..loadorder import Worker, make_plan, read_mods
from ..util import log_info, log_warning, tr

ORDER_FILTER = "BG3 Mod Manager load orders (*.json *.txt *.tsv *.lsx);;All files (*)"
PROFILE_FILTER = "Shared BG3 profiles (*.json);;All files (*)"
MODIO_KEY_SETTING = "modio_api_key"

# a row of the review window: (name, what happens, [(label, url)], warn)
Row = tuple[str, str, list[tuple[str, str]], bool]


def _fmt(text: str, *values: Any) -> str:
    for i, value in enumerate(values):
        text = text.replace("{" + str(i) + "}", str(value))
    return text


def _note(note: str) -> str:
    return {
        "oauth": tr("mod.io only gives this file to a signed-in user: download it in the game or on its page"),
        "no mod.io key": tr("add your mod.io API key in Settings > Plugins to download it"),
        "no file id": tr("the profile doesn't say which file: pick it on its page"),
        "download failed": tr("the download failed"),
        "failed": tr("the download failed"),
        "not installed": tr("it wasn't installed"),
        "canceled": tr("canceled"),
    }.get(note, note)


class ListsFlow:
    # how mod.io is asked and its files fetched (the tests replace them)
    modio_fetch = None
    modio_opener = None

    def __init__(self, game, organizer, ui):
        self.game, self.organizer, self.ui = game, organizer, ui

    # ------------------------------------------------------------ helpers

    def _in_worker(
        self,
        title: str,
        maximum: int,
        work: Callable[[Callable[..., None], Callable[[], bool]], Any],
        partial: bool = False,
    ):
        """work(progress, canceled) in a thread under one progress window,
        opened once and closed when the work ends. progress(done, label=,
        maximum=) moves the bar, changes its text or its length (a second
        step in the same window). On Cancel: None, or with partial the
        work's own result (it stops after the item it is on).

        Qt's progress window closes and resets itself when it reaches its
        maximum, and a window shown again at once opened and closed over and
        over (it flickered until the work ended): it never closes by itself
        here, and is only told what changed."""
        progress = self.game.progress_window(title, max(maximum, 1))
        for setter in ("setAutoClose", "setAutoReset"):
            if hasattr(progress, setter):
                getattr(progress, setter)(False)
        state: dict[str, Any] = {"done": 0, "max": max(maximum, 1), "label": "", "cancel": False}

        def report(done: int, label: str | None = None, maximum: int | None = None) -> None:
            if maximum is not None:
                state["max"] = max(int(maximum), 1)
            if label is not None:
                state["label"] = label
            state["done"] = int(done)

        worker = Worker(lambda: work(report, lambda: state["cancel"]))
        worker.start()
        shown: tuple = (state["max"], None, "")
        try:
            while worker.is_alive():
                worker.join(0.02)
                now = (state["max"], min(state["done"], state["max"]), state["label"])
                if now != shown:
                    if now[0] != shown[0]:
                        progress.setMaximum(now[0])
                    if now[2] != shown[2] and now[2]:
                        progress.setLabelText(now[2])
                    progress.setValue(now[1])
                    shown = now
                self.game.process_events()
                if not state["cancel"] and progress.wasCanceled():
                    state["cancel"] = True
        finally:
            progress.close()
        worker.join()
        if worker.error is not None and not (state["cancel"] and type(worker.error).__name__ == "Canceled"):
            raise worker.error
        if state["cancel"] and not partial:
            return None
        return worker.result

    def installed(self) -> list[lists.InstalledMod] | None:
        launch = self.game.launch()
        mods, downloads = lists.instance_mods(self.organizer)
        divine = launch._divine()
        return self._in_worker(
            "Reading the mods' paks",
            len(mods),
            lambda progress, canceled: lists.read_installed(
                mods, downloads, launch.cache, divine, canceled, progress
            ),
        )

    def _apply(self, wanted: list[str], turn_off: list[str]) -> dict[str, int]:
        result = lists.apply_order(self.organizer.modList(), wanted, True, turn_off)
        try:
            self.game.invalidate_problems()
        except Exception:  # noqa: BLE001
            pass
        return result

    # ------------------------------------------- BG3 Mod Manager's orders

    def import_bg3mm(self) -> dict[str, Any] | None:
        path = self.ui.open_file(tr("Import a BG3 Mod Manager load order"), tr(ORDER_FILTER))
        if path is None:
            return None
        try:
            entries = lists.read_order_file(Path(path))
        except lists.ListError as e:
            self.ui.error(tr("Import a BG3 Mod Manager load order"), _fmt(tr("{0} couldn't be read as a load order: {1}"), Path(path).name, e))
            return None
        installed = self.installed()
        if installed is None:
            return None
        matches = lists.match_entries(entries, installed)
        wanted = lists.ordered_mods(matches)
        others = lists.paks_not_listed(installed, wanted)
        rows: list[Row] = []
        for m in matches:
            if m.mod:
                how = {"uuid": tr("by its UUID"), "pak": tr("by its pak"), "name": tr("by its name")}[m.how]
                rows.append((m.entry.label(), _fmt(tr("{0} ({1})"), m.mod, how), [], False))
            else:
                rows.append((m.entry.label(), tr("Not installed"), lists.search_links(m.entry.label(), m.entry.urls), True))
        missing = sum(1 for m in matches if not m.mod)
        summary = _fmt(
            tr("{0} mods in {1}: {2} found in this instance, {3} missing. Applying puts the found ones in this order in MO2's mod list and activates them; the missing ones are left for you, with a link to look for each."),
            len(matches), Path(path).name, len(matches) - missing, missing,
        )
        option = None
        if others:
            option = _fmt(tr("Also turn off the {0} other active mods with paks (the Script Extender and loose-file mods stay on)"), len(others))
        accepted, turn_off = self.ui.review(tr("Import a BG3 Mod Manager load order"), summary, rows, option, tr("Apply"))
        if not accepted:
            return None
        result = self._apply(wanted, others if turn_off else [])
        result["missing"] = missing
        self.ui.message(
            tr("Import a BG3 Mod Manager load order"),
            _fmt(
                tr("Done: {0} mods in the list's order, {1} activated, {2} turned off. {3} missing mods weren't changed."),
                len(wanted), result["activated"], result["turned_off"], missing,
            ),
        )
        log_info(f"BG3 Mod Manager order {path} applied: {result}")
        return result

    # ------------------------------------------------------ shared profiles

    def _profile_name(self) -> str:
        try:
            return str(self.organizer.profileName())
        except Exception:  # noqa: BLE001
            return Path(self.organizer.profilePath()).name

    def export_profile(self) -> dict[str, Any] | None:
        name = self._profile_name()
        path = self.ui.save_file(
            tr("Export a shared profile"), f"{name} - BG3 profile.json", tr(PROFILE_FILTER)
        )
        if path is None:
            return None
        launch = self.game.launch()
        active = [(m.name(), Path(m.absolutePath())) for m in self.game.active_mods()]
        mods, downloads = lists.instance_mods(self.organizer)
        divine = launch._divine()
        has_se = self.game.has_script_extender()

        def work(progress, canceled):
            installed = lists.read_installed(mods, downloads, launch.cache, divine, canceled, progress)
            entries = read_mods(active, launch.cache, divine, canceled=canceled)
            plan = make_plan(entries, None, keep_external=False, has_script_extender=has_se)
            return installed, plan.modules

        try:
            found = self._in_worker("Reading the mods' paks", len(mods), work)
        except Exception as e:  # noqa: BLE001 - Canceled from read_mods, or a read error
            if type(e).__name__ != "Canceled":
                log_warning(f"couldn't read the mods for the export: {e}")
                self.ui.error(tr("Export a shared profile"), str(e))
            return None
        if found is None:
            return None
        installed, order = found
        data = shared_profile.export_profile(installed, order, name, self.game.gameVersion())
        try:
            shared_profile.write_profile(Path(path), data)
        except OSError as e:
            self.ui.error(tr("Export a shared profile"), _fmt(tr("{0} couldn't be written: {1}"), path, e))
            return None
        kinds = {"nexus": 0, "modio": 0, "manual": 0}
        manual = []
        for mod in data["mods"]:
            kind = mod["source"]["type"]
            kinds[kind] += 1
            if kind == "manual":
                manual.append(mod["name"])
        text = _fmt(
            tr("{0} active mods written to {1}: {2} from Nexus Mods, {3} from mod.io, {4} that whoever imports it gets by hand."),
            len(data["mods"]), Path(path).name, kinds["nexus"], kinds["modio"], kinds["manual"],
        )
        if manual:
            shown = manual[:15]
            text += "\n\n" + "\n".join(f"• {m}" for m in shown)
            if len(manual) > len(shown):
                text += "\n" + _fmt(tr("and {0} more"), len(manual) - len(shown))
        self.ui.message(tr("Export a shared profile"), text)
        return data

    def import_profile(self) -> dict[str, Any] | None:
        title = tr("Import a shared profile")
        path = self.ui.open_file(title, tr(PROFILE_FILTER))
        if path is None:
            return None
        try:
            data = shared_profile.read_profile(Path(path))
        except shared_profile.ProfileError as e:
            self.ui.error(title, _fmt(tr("{0} couldn't be read as a shared profile: {1}"), Path(path).name, e))
            return None
        installed = self.installed()
        if installed is None:
            return None
        key = str(self.game.setting(MODIO_KEY_SETTING) or "")
        items = shared_profile.plan_import(data, installed, key)
        counts = shared_profile.summary_counts(items)
        listed = {i.installed for i in items if i.installed}
        others = [m.name for m in installed if m.active and m.name not in listed]
        summary = _fmt(
            tr("{0}: {1} mods. {2} are installed already, {3} will be downloaded from Nexus Mods and {4} from mod.io, {5} are for you to get by hand. Then the mods are put in the profile's order and activated."),
            data.get("name") or Path(path).stem, len(items), counts["use"], counts["nexus"], counts["modio"], counts["manual"],
        )
        if counts["nexus"]:
            summary += " " + tr("Nexus downloads from MO2 need a Premium account; without one, open each mod's page and use \"Mod Manager Download\".")
        option = _fmt(tr("Also turn off the {0} active mods that aren't in the profile"), len(others)) if others else None
        accepted, turn_off = self.ui.review(title, summary, self.profile_rows(items), option, tr("Import"))
        if not accepted:
            return None
        turn_off_list = others if turn_off else []

        # mod.io: downloaded and installed now
        if counts["modio"]:
            downloads = Path(self.organizer.downloadsPath())
            step = tr("Mod {0} of {1}: {2}")
            total = counts["modio"]

            def download(progress, canceled):
                done = []

                def one_more(name: str) -> None:
                    label = step.replace("{0}", str(len(done) + 1)).replace("{1}", str(total)).replace("{2}", name)
                    progress(len(done), label=label)
                    done.append(name)

                return shared_profile.download_modio(
                    items, key, downloads, fetch=self.modio_fetch, opener=self.modio_opener,
                    progress=one_more, canceled=canceled,
                )

            # one window for every download; Cancel stops after the one it is
            # on, and what was downloaded is installed all the same
            got = self._in_worker("Downloading from mod.io", counts["modio"], download, partial=True)
            for item, archive in got or []:
                mod = self._install(archive, item.name)
                if mod:
                    item.installed, item.action = mod, "use"
                else:
                    item.action, item.note = "manual", "not installed"
            if got is None:
                for item in items:
                    if item.action == "modio":
                        item.action, item.note = "manual", "canceled"

        # Nexus: MO2 downloads them; each is installed when it finishes
        pending = shared_profile.PendingImport(items, turn_off_list)
        started = self._start_nexus(pending) if pending.waiting else 0
        result = self._apply(shared_profile.order_after_import(items), turn_off_list)
        if started:
            self.game.pending_shared_import = (pending, self.ui)
        self.ui.result(title, self.result_text(items, started), self.profile_rows(items, done=True))
        return {"items": items, "started": started, **result}

    # ------------------------------------------------ mod.io's info

    def complete_modio(self) -> dict[str, Any] | None:
        """The mods from the game's mod manager without a page get mod.io's
        page, summary (as notes, where they have none) and category."""
        title = tr("Complete mods with mod.io info")
        key = str(self.game.setting(MODIO_KEY_SETTING) or "").strip()
        if not key:
            self.ui.error(
                title,
                tr(
                    "This needs your read-only mod.io API key (mod.io > your account > API "
                    "access): add it in Settings > Plugins > Baldur's Gate 3 Plugin > modio_api_key."
                ),
            )
            return None
        rows = modio_mods.mod_rows(self.organizer)
        mods, downloads = lists.instance_mods(self.organizer)
        launch = self.game.launch()
        divine = launch._divine()
        fetch = self.modio_fetch
        step = tr("Mod {0} of {1}: {2}")
        reading = tr("Reading the mods' paks")
        asking_label = tr("Asking mod.io")
        asked_for = {"count": 0, "listed": False}
        refused: list[str] = []

        def find(progress, canceled):
            progress(0, label=reading)
            installed = lists.read_installed(mods, downloads, launch.cache, divine, canceled, progress)
            if canceled():
                return []
            wanted = modio_mods.candidates(rows, installed)
            asked_for["count"], asked_for["listed"] = len(wanted), True
            progress(0, label=asking_label, maximum=len(wanted))

            def asking(index: int, name: str) -> None:
                label = None
                if name:
                    label = step.replace("{0}", str(index + 1)).replace("{1}", str(len(wanted))).replace("{2}", name)
                progress(index, label=label)

            return modio_mods.ask_modio(key, wanted, fetch, asking, canceled, refused)

        # one window for the whole run: the paks are read, then each mod is
        # asked for; Cancel stops after the mod it is on
        answers = self._in_worker("Asking mod.io", len(mods), find, partial=True) or []
        if not asked_for["listed"]:
            # canceled while the paks were read: nothing was asked or changed
            return None
        if not answers and not asked_for["count"]:
            self.ui.message(title, tr("Every mod from the game's mod manager has its page already."))
            return {"done": [], "missing": [], "not_asked": 0}
        result = modio_mods.apply_info(self.organizer, answers)
        result["not_asked"] = asked_for["count"] - len(answers)
        text = _fmt(
            tr("{0} mods completed with mod.io's page, summary and category; {1} weren't found on mod.io."),
            len(result["done"]), len(result["missing"]),
        )
        if refused:
            text += "\n\n" + _fmt(
                tr("mod.io refused the search (HTTP {0}): this game may not accept API keys from other programs. Nothing more was asked; MO2's log has mod.io's own message."),
                refused[0],
            )
        elif result["not_asked"] > 0:
            text += " " + _fmt(
                tr("{0} weren't asked for (canceled, or mod.io couldn't be reached): run this again for them."),
                result["not_asked"],
            )
        if result["missing"]:
            shown = result["missing"][:15]
            text += "\n\n" + "\n".join(f"• {m}" for m in shown)
            if len(result["missing"]) > len(shown):
                text += "\n" + _fmt(tr("and {0} more"), len(result["missing"]) - len(shown))
        self.ui.message(title, text)
        return result

    def check_modio_updates(self) -> list[str] | None:
        """The mods with a mod.io page that mod.io has a newer version of get
        MO2's update arrow, and are listed."""
        from ..modio import ModIoError

        title = tr("Check mod.io for updates")
        key = str(self.game.setting(MODIO_KEY_SETTING) or "").strip()
        if not key:
            self.ui.error(
                title,
                tr(
                    "This needs your read-only mod.io API key (mod.io > your account > API "
                    "access): add it in Settings > Plugins > Baldur's Gate 3 Plugin > modio_api_key."
                ),
            )
            return None
        rows = modio_mods.update_rows(self.organizer)
        if not rows:
            self.ui.message(title, tr("No mod has a mod.io page yet: Complete Mods With mod.io Info gives them one."))
            return []
        fetch = self.modio_fetch
        failed: list[str] = []

        def ask(progress, canceled):
            progress(0, label=tr("Asking mod.io"))
            try:
                return modio_mods.ask_updates(key, rows, fetch)
            except ModIoError as e:
                log_warning(str(e))
                failed.append(str(e))
                return []

        newer = self._in_worker("Asking mod.io", 1, ask)
        if newer is None:
            return None
        if failed:
            self.ui.error(title, tr("mod.io couldn't be asked; MO2's log has mod.io's own message."))
            return None
        marked = modio_mods.mark_updates(self.organizer, newer)
        if not marked:
            self.ui.message(title, _fmt(tr("All {0} mods from mod.io are up to date."), len(rows)))
            return []
        lines = "\n".join(
            f"• {row['name']}: {row['version'] or '?'} → {info['version']}" for row, info in newer
        )
        self.ui.message(
            title,
            _fmt(tr("{0} mods have a newer version on mod.io:"), len(marked))
            + "\n\n" + lines + "\n\n"
            + tr(
                "Update them in the game's own mod manager (Mods in the main menu); when "
                "the game closes, MO2 takes the new paks into these same mods."
            ),
        )
        return marked

    def _install(self, archive: Path, name: str) -> str | None:
        try:
            mod = self.organizer.installMod(str(archive), name)
        except Exception as e:  # noqa: BLE001 - this mod is left to the user
            log_warning(f"couldn't install {archive.name}: {e}")
            return None
        return mod.name() if mod is not None else None

    def _start_nexus(self, pending: shared_profile.PendingImport) -> int:
        try:
            manager = self.organizer.downloadManager()
        except Exception as e:  # noqa: BLE001
            log_warning(f"no download manager: {e}")
            manager = None
        started = 0
        for (mod_id, file_id), item in list(pending.waiting.items()):
            try:
                manager.startDownloadNexusFile(mod_id, file_id)
                started += 1
            except Exception as e:  # noqa: BLE001 - this mod is left to the user
                log_warning(f"couldn't start the Nexus download of {item.name}: {e}")
                pending.failed(item)
        if started:
            connect_downloads(self.game, self.organizer, manager)
        return started

    @staticmethod
    def profile_rows(items: list[shared_profile.ImportItem], done: bool = False) -> list[Row]:
        rows: list[Row] = []
        for item in items:
            links = [(tr("Page"), item.page())] if item.page() else []
            if item.action == "use":
                status = _fmt(tr("In the profile: {0}") if done else tr("Installed: {0}"), item.installed)
                warn = False
            elif item.action == "nexus":
                status = tr("Downloading from Nexus Mods") if done else tr("Will be downloaded from Nexus Mods")
                warn = False
            elif item.action == "modio":
                status = tr("Will be downloaded from mod.io")
                warn = False
            else:
                status = tr("Get it by hand")
                if item.note:
                    status += ": " + _note(item.note)
                if not links:
                    links = lists.search_links(item.name)
                warn = True
            rows.append((item.name, status, links, warn))
        return rows

    @staticmethod
    def result_text(items: list[shared_profile.ImportItem], started: int) -> str:
        counts = shared_profile.summary_counts(items)
        text = _fmt(
            tr("{0} mods are in the profile's order and active. {1} are left for you: their pages are below."),
            counts["use"], counts["manual"],
        )
        if started:
            text += " " + _fmt(
                tr("{0} Nexus downloads were asked for: each is installed when it finishes, and the order is applied again after the last one. If one doesn't show in the Downloads tab, get it from its page."),
                started,
            )
        return text


# --------------------------------------------------- Nexus downloads, later


def connect_downloads(game, organizer, manager) -> None:
    """MO2's finished downloads go to the pending import (once per session)."""
    if getattr(game, "_shared_import_hooked", False) or manager is None:
        return
    from PyQt6.QtCore import QTimer

    def complete(index: int) -> None:
        QTimer.singleShot(0, lambda: download_finished(game, organizer, manager, index))

    def failed(index: int) -> None:
        QTimer.singleShot(0, lambda: download_finished(game, organizer, manager, index, ok=False))

    manager.onDownloadComplete(complete)
    manager.onDownloadFailed(failed)
    game._shared_import_hooked = True


def download_finished(game, organizer, manager, index: int, ok: bool = True) -> None:
    held = getattr(game, "pending_shared_import", None)
    if not held:
        return
    pending, ui = held
    try:
        archive = Path(manager.downloadPath(index))
    except Exception:  # noqa: BLE001
        return
    item = pending.item_for(*shared_profile.download_ids(archive))
    if item is None:
        return
    if ok:
        flow = ListsFlow(game, organizer, ui)
        pending.installed(item, flow._install(archive, item.name))
    else:
        pending.failed(item)
    if pending.done():
        game.pending_shared_import = None
        flow = ListsFlow(game, organizer, ui)
        flow._apply(shared_profile.order_after_import(pending.items), pending.turn_off)
        ui.result(
            tr("Import a shared profile"),
            flow.result_text(pending.items, 0),
            flow.profile_rows(pending.items, done=True),
        )


# ------------------------------------------------------------- the windows


class QtUI:
    def __init__(self, parent=None):
        self.parent = parent

    def open_file(self, title: str, filters: str) -> Path | None:
        from PyQt6.QtWidgets import QFileDialog

        path, _ = QFileDialog.getOpenFileName(self.parent, title, "", filters)
        return Path(path) if path else None

    def save_file(self, title: str, default: str, filters: str) -> Path | None:
        from PyQt6.QtWidgets import QFileDialog

        from ..after_game import clean_mod_name

        path, _ = QFileDialog.getSaveFileName(self.parent, title, clean_mod_name(default), filters)
        return Path(path) if path else None

    def error(self, title: str, text: str) -> None:
        from PyQt6.QtWidgets import QMessageBox

        QMessageBox.warning(self.parent, title, text)

    def message(self, title: str, text: str) -> None:
        from PyQt6.QtWidgets import QMessageBox

        QMessageBox.information(self.parent, title, text)

    def review(self, title: str, summary: str, rows: list[Row], option: str | None, accept: str) -> tuple[bool, bool]:
        dialog = ListDialog(self.parent, title, summary, rows, option, accept)
        accepted = dialog.exec() == 1
        return accepted, dialog.option_checked()

    def result(self, title: str, summary: str, rows: list[Row]) -> None:
        ListDialog(self.parent, title, summary, rows, None, None).exec()


def ListDialog(parent, title: str, summary: str, rows: list[Row], option: str | None, accept: str | None):
    """A list of mods, what happens to each and where to find it."""
    from PyQt6.QtCore import Qt
    from PyQt6.QtGui import QColor
    from PyQt6.QtWidgets import (
        QCheckBox,
        QDialog,
        QDialogButtonBox,
        QHeaderView,
        QLabel,
        QTableWidget,
        QTableWidgetItem,
        QVBoxLayout,
    )

    dialog = QDialog(parent)
    dialog.setWindowTitle(title)
    dialog.resize(860, 560)
    layout = QVBoxLayout(dialog)
    label = QLabel(summary)
    label.setWordWrap(True)
    layout.addWidget(label)
    table = QTableWidget(len(rows), 3)
    table.setHorizontalHeaderLabels([tr("Mod"), tr("What happens"), tr("Where to get it")])
    table.setEditTriggers(QTableWidget.EditTrigger.NoEditTriggers)
    table.setSelectionBehavior(QTableWidget.SelectionBehavior.SelectRows)
    table.verticalHeader().setVisible(False)
    for r, (name, status, links, warn) in enumerate(rows):
        table.setItem(r, 0, QTableWidgetItem(name))
        item = QTableWidgetItem(status)
        item.setToolTip(status)
        if warn:
            item.setForeground(QColor(Qt.GlobalColor.darkYellow))
        table.setItem(r, 1, item)
        if links:
            link = QLabel(" · ".join(f'<a href="{html.escape(u, quote=True)}">{html.escape(lbl)}</a>' for lbl, u in links))
            link.setOpenExternalLinks(True)
            link.setTextInteractionFlags(Qt.TextInteractionFlag.TextBrowserInteraction)
            table.setCellWidget(r, 2, link)
    header = table.horizontalHeader()
    header.setSectionResizeMode(0, QHeaderView.ResizeMode.Interactive)
    header.setSectionResizeMode(1, QHeaderView.ResizeMode.Stretch)
    header.setSectionResizeMode(2, QHeaderView.ResizeMode.ResizeToContents)
    table.setColumnWidth(0, 280)
    layout.addWidget(table)
    box = QCheckBox(option) if option else None
    if box is not None:
        layout.addWidget(box)
    if accept:
        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Cancel)
        ok = buttons.addButton(accept, QDialogButtonBox.ButtonRole.AcceptRole)
        ok.setDefault(True)
        buttons.accepted.connect(dialog.accept)
    else:
        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Close)
    buttons.rejected.connect(dialog.reject)
    layout.addWidget(buttons)
    dialog.option_checked = lambda: bool(box is not None and box.isChecked())
    return dialog
