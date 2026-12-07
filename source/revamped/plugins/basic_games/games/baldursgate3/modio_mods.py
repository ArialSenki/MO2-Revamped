"""The mods that came from the game's mod manager (mod.io): completing them
with what mod.io says of them, and a reminder to unsubscribe when one is
removed in MO2 (the game downloads a subscribed mod again).

Such a mod is known by its meta.ini comments, which start with "mod.io" in
every language (after_game.write_mod_info), or by its paks' PublishHandle.
The PublishHandle is not the mod.io id (mod.io answers 404 for it), so mod.io
is asked by the mod's name.

MO2 keeps each mod's meta.ini in memory and writes it whole from there
(ModInfoRegular::saveMeta), so the page and the category go through the
live mod's setUrl and addCategory. Only the notes, which have no setter, are
written to meta.ini, and MO2 reads them at the refresh that follows.
"""

from __future__ import annotations

from pathlib import Path
from typing import Any, Callable, Iterable

from .util import log_info, log_warning, tr

WARN_SETTING = "warn_unsubscribe_modio"
NOTICE_DELAY_MS = 400


def is_modio_comment(text: Any) -> bool:
    return str(text or "").strip().casefold().startswith("mod.io")


def _live_mods(organizer) -> list[tuple[str, Any]]:
    modlist = organizer.modList()
    out = []
    for name in modlist.allModsByProfilePriority():
        mod = modlist.getMod(name)
        if mod is None or mod.isSeparator() or mod.isForeign() or mod.isOverwrite():
            continue
        out.append((name, mod))
    return out


def _text(mod, getter: str) -> str:
    try:
        return str(getattr(mod, getter)() or "")
    except Exception:  # noqa: BLE001 - an old mobase without it
        return ""


# ------------------------------------------------------ completing the mods


def _nexus_id(mod) -> int:
    try:
        return max(int(mod.nexusId() or 0), 0)
    except Exception:  # noqa: BLE001 - not known: meta.ini's modid decides
        return 0


def mod_rows(organizer) -> list[dict[str, Any]]:
    """Each mod's name, folder, comments, page and notes, read on MO2's thread."""
    return [
        {
            "name": name,
            "path": Path(mod.absolutePath()),
            "comments": _text(mod, "comments"),
            "url": _text(mod, "url"),
            "notes": _text(mod, "notes"),
            "nexus": _nexus_id(mod),
        }
        for name, mod in _live_mods(organizer)
    ]


def candidates(rows: list[dict[str, Any]], installed) -> list[dict[str, Any]]:
    """The mods from the game's mod manager without a page yet: their
    comments start with "mod.io" and they aren't Nexus mods. Not by the
    paks' PublishHandle: nearly every pak has one, Nexus mods included. Each
    comes with the name to ask mod.io for (its module's, as the game's mod
    manager names it, else the mod's)."""
    modules = {m.name: m for m in installed}
    out = []
    for row in rows:
        if row["url"].strip() or not is_modio_comment(row["comments"]):
            continue
        item = modules.get(row["name"])
        if row.get("nexus", 0) > 0 or (item is not None and item.nexus_id > 0):
            continue
        names = [m.get("name") or "" for m in (item.modules if item is not None else [])]
        out.append(dict(row, ask=next((n for n in names if n.strip()), row["name"])))
    return out


def ask_modio(
    key: str,
    wanted: list[dict[str, Any]],
    fetch=None,
    progress: Callable[[int, str], None] = lambda index, name: None,
    canceled: Callable[[], bool] = lambda: False,
    refused: list[str] | None = None,
) -> list[tuple[dict[str, Any], dict | None]]:
    """mod.io's info for each candidate, asked by name one at a time (runs
    in a worker thread): progress(index, name) before each, and canceled()
    stops after the mod it is on. Only the mods asked are returned; a
    mod.io that can't be reached or refuses the search stops the rest (its
    HTTP code goes into refused)."""
    from .modio import ModIo, ModIoError

    client = ModIo(key, fetch)
    answers: list[tuple[dict[str, Any], dict | None]] = []
    for index, row in enumerate(wanted):
        if canceled():
            break
        progress(index, row["ask"])
        info = None
        try:
            info = client.mod_named(row["ask"])
            if info is None:
                log_warning(f"mod.io doesn't know {row['ask']}")
        except ModIoError as e:
            log_warning(str(e))
            # the search itself refused (a name not found is an empty list,
            # never an error): the game doesn't take this key, or mod.io is
            # down; asking for the rest would only repeat it
            if e.code in (401, 403, 404) or "reached" in str(e) or "know the game" in str(e):
                if refused is not None:
                    refused.append(str(e.code) if e.code else "-")
                answers.append((row, None))
                break
        except (KeyError, TypeError, ValueError) as e:
            log_warning(f"mod.io's answer for {row['ask']} couldn't be read: {type(e).__name__}")
        answers.append((row, info))
    progress(len(answers), "")
    return answers


def write_notes(folder: Path, notes: str) -> bool:
    from PyQt6.QtCore import QSettings

    path = folder / "meta.ini"
    if not path.is_file():
        return False
    meta = QSettings(str(path), QSettings.Format.IniFormat)
    meta.setValue("notes", notes)
    meta.sync()
    return meta.status() == QSettings.Status.NoError


def apply_info(organizer, answers: list[tuple[dict[str, Any], dict | None]]) -> dict[str, list[str]]:
    """Writes what mod.io said: the summary as notes where the mod has
    none (then a refresh, so MO2 reads them), then the page and the category
    through the live mods. Returns the mods completed and not found."""
    done: list[str] = []
    missing: list[str] = []
    notes_written = False
    for row, info in answers:
        if not info:
            missing.append(row["name"])
            continue
        summary = str(info.get("summary") or "").strip()
        if summary and not row["notes"].strip():
            try:
                notes_written |= write_notes(row["path"], summary)
            except Exception as e:  # noqa: BLE001 - the rest is written all the same
                log_warning(f"couldn't write the notes of {row['name']}: {e}")
    if notes_written:
        # MO2 reads the notes again only from a mod it makes anew
        organizer.refresh()
    modlist = organizer.modList()
    for row, info in answers:
        if not info:
            continue
        mod = modlist.getMod(row["name"])
        if mod is None:
            missing.append(row["name"])
            continue
        try:
            if info.get("url") and not _text(mod, "url").strip():
                mod.setUrl(str(info["url"]))
            if info.get("category"):
                mod.addCategory(str(info["category"]))
            done.append(row["name"])
        except Exception as e:  # noqa: BLE001
            log_warning(f"couldn't complete {row['name']} with mod.io's info: {e}")
            missing.append(row["name"])
    log_info(f"mod.io info: {len(done)} mods completed, not found: {', '.join(missing) or 'none'}")
    return {"done": done, "missing": missing}


# -------------------------------------------- the reminder to unsubscribe


def show_unsubscribe_notice(game, names: list[str]) -> None:
    """A notice that doesn't stop MO2, with "Don't show this again"."""
    from PyQt6.QtCore import Qt
    from PyQt6.QtWidgets import QCheckBox, QMessageBox

    box = QMessageBox(getattr(game, "main_window", None))
    box.setIcon(QMessageBox.Icon.Information)
    box.setWindowTitle(tr("Mods from the game's mod manager"))
    box.setText(unsubscribe_text(names))
    box.setStandardButtons(QMessageBox.StandardButton.Ok)
    box.setWindowModality(Qt.WindowModality.NonModal)
    box.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
    again = QCheckBox(tr("Don't show this again"))
    box.setCheckBox(again)

    def closed(*_args) -> None:
        if again.isChecked():
            game.set_setting(WARN_SETTING, False)

    box.finished.connect(closed)
    box.show()
    game._unsubscribe_notice = box


def unsubscribe_text(names: list[str]) -> str:
    return tr(
        "Cancel your subscription to {0} in the game's mod manager (or on mod.io); "
        "otherwise the game will download it again."
    ).replace("{0}", ", ".join(names))


class RemovalWatch:
    """Remembers which mods came from mod.io, so a removal (MO2 gives only
    the name, the folder is gone) can be told apart; several removals at
    once make one notice."""

    def __init__(
        self,
        game,
        organizer,
        notify: Callable[[Any, list[str]], None] | None = None,
        schedule: Callable[[int, Callable[[], None]], None] | None = None,
    ):
        self.game, self.organizer = game, organizer
        self.names: set[str] = set()
        self.pending: list[str] = []
        self._notify = notify or show_unsubscribe_notice
        if schedule is None:
            from PyQt6.QtCore import QTimer

            schedule = QTimer.singleShot
        self._schedule = schedule

    def remember(self) -> None:
        """The mod.io mods of the instance, added to those known. Never
        dropped here: MO2 turns mods off (a state change) while it removes
        them, and a name dropped then would miss its notice."""
        try:
            self.names |= {
                name for name, mod in _live_mods(self.organizer) if is_modio_comment(_text(mod, "comments"))
            }
        except Exception as e:  # noqa: BLE001 - the notice is only a help
            log_warning(f"couldn't list the mods from mod.io: {e}")

    def add(self, names: Iterable[str]) -> None:
        self.names.update(names)

    def installed(self, mod) -> None:
        if is_modio_comment(_text(mod, "comments")):
            self.names.add(mod.name())

    def removed(self, name: str) -> None:
        if name not in self.names:
            return
        self.names.discard(name)
        if not self.game.setting(WARN_SETTING):
            return
        self.pending.append(name)
        if len(self.pending) == 1:
            self._schedule(NOTICE_DELAY_MS, self.flush)

    def flush(self) -> None:
        names, self.pending = self.pending, []
        if names:
            try:
                self._notify(self.game, names)
            except Exception as e:  # noqa: BLE001
                log_warning(f"couldn't show the notice about mod.io subscriptions: {e}")
