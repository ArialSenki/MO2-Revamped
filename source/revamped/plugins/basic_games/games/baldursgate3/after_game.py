"""What the plugin does once the game has closed, besides the load order:
the Script Extender's errors of that run in MO2's log, and the paks the
in-game mod manager (mod.io) installed made MO2 mods of the profile.

The game's new paks reach Overwrite\\Mods: with the virtual file system at
once, on a real deployment when it is given back (a few seconds after the
game). Only paks written during the run are taken, so a pak MO2 packed itself
before the start (a mod workspace) or one the user put there stays.
"""

from __future__ import annotations

import json
import os
import re
import shutil
import time
from pathlib import Path
from typing import Callable

from .util import log_debug, log_info, log_warning, tr

# lines of the Script Extender's logs that are errors
_ERROR_RE = re.compile(
    r"\[(?:E|ERROR|Error)\]|^\s*(?:\[[^\]]*\]\s*)*(?:ERROR|Error)\b|\bLua error\b|"
    r"\berror loading\b|\bstack traceback\b"
)
ERRORS_SHOWN = 15
SE_LOCAL_FOLDER = "BG3ScriptExtender"
# how long the plugin waits for a real deployment to be given back
GIVE_BACK_WAIT_SECONDS = 120
_POLL_MS = 2000
_SLOW_POLL_MS = 30000


def se_log_folders(docs: Path, game_dir: Path, local: Path | None = None) -> list[Path]:
    """Where the Script Extender writes its logs: its documents folder's
    LogFiles and Logs, the LogDirectory its ScriptExtenderSettings.json (in
    bin) names, and, with `local` (%LOCALAPPDATA%), the BG3ScriptExtender
    folder where MO2 Revamped's Script Extender writes Extender.log and
    Updater.log."""
    folders = [docs / "Script Extender" / "LogFiles", docs / "Script Extender" / "Logs"]
    if local is not None:
        folders.append(local / SE_LOCAL_FOLDER)
    settings = game_dir / "bin" / "ScriptExtenderSettings.json"
    try:
        configured = json.loads(settings.read_text(encoding="utf-8-sig")).get("LogDirectory")
    except (OSError, ValueError, AttributeError):
        configured = None
    if isinstance(configured, str) and configured.strip():
        path = Path(configured.strip())
        folders.append(path if path.is_absolute() else game_dir / "bin" / path)
    return folders


def se_errors(folders: list[Path], since: float) -> list[str]:
    """The error lines of the logs written since `since`, as "<log>: <line>"."""
    out: list[str] = []
    for folder in folders:
        # BG3ScriptExtender also holds the DLL cache: its own logs only
        files = folder.glob("*") if folder.name == SE_LOCAL_FOLDER else folder.rglob("*")
        try:
            logs = sorted(
                (p for p in files if p.is_file() and p.suffix.casefold() in (".log", ".txt")),
                key=lambda p: p.stat().st_mtime,
            )
        except OSError:
            continue
        for log in logs:
            try:
                if log.stat().st_mtime < since:
                    continue
                text = log.read_text(encoding="utf-8", errors="replace")
            except OSError:
                continue
            for line in text.splitlines():
                if _ERROR_RE.search(line):
                    out.append(f"{log.name}: {line.strip()}")
    return out


def report_se_errors(game, since: float) -> list[str]:
    docs = Path(game.documentsDirectory().absolutePath())
    game_dir = Path(game.gameDirectory().absolutePath())
    local = os.environ.get("LOCALAPPDATA")
    errors = se_errors(se_log_folders(docs, game_dir, Path(local) if local else None), since)
    game.se_errors = errors
    # the problem list shows them
    invalidate = getattr(game, "invalidate_problems", None)
    if callable(invalidate):
        try:
            invalidate()
        except Exception:  # noqa: BLE001 - shown at the next refresh then
            pass
    if errors:
        shown = errors[:ERRORS_SHOWN]
        more = len(errors) - len(shown)
        log_warning(
            f"the Script Extender logged {len(errors)} errors on this start (MO2's "
            "problem list has them too):\n  "
            + "\n  ".join(shown)
            + (f"\n  and {more} more" if more > 0 else "")
        )
    return errors


def workspace_pak_names(organizer, overwrite: Path) -> set[str]:
    """The names of the paks MO2 packs from the mods' workspaces into
    Overwrite/Mods before a start (launch._pack): MO2's own, never a pak
    the game's mod manager installed."""
    from .loadorder import packable_folders, workspace_pak

    names: set[str] = set()
    try:
        mods = organizer.modList()
        for name in mods.allModsByProfilePriority():
            mod = mods.getMod(name)
            if mod is None or mod.isOverwrite() or mod.isSeparator():
                continue
            path = Path(mod.absolutePath())
            for folder in packable_folders(path):
                names.add(workspace_pak(overwrite, name, folder).name.casefold())
    except Exception as e:  # noqa: BLE001 - then only the time decides
        log_warning(f"couldn't list the mods' workspaces: {e}")
    return names


def new_paks(overwrite: Path, since: float, exclude: set[str] | None = None) -> list[Path]:
    folder = overwrite / "Mods"
    exclude = exclude or set()
    try:
        return sorted(
            p
            for p in folder.glob("*.pak")
            if p.is_file() and p.stat().st_mtime >= since and p.name.casefold() not in exclude
        )
    except OSError:
        return []


def take_back_collected(game, since: float) -> bool:
    """The modsettings.lsx the game left in its folder, which the core
    collected aside when it gave the deployment back, becomes the profile's
    (the one the start was for, also when another is selected by now) if it is newer than the start and differs. after_run takes it back from
    the game's folder already when MO2 waited for the game; this is for when
    it didn't (the interface unlocked, or never locked): then after_run came
    before the game wrote anything."""
    from .deploy import state_dir
    from .loadorder import write

    collected = state_dir(game) / "collected"
    try:
        copies = sorted(
            (s / "profile" / "modsettings.lsx" for s in collected.iterdir() if s.is_dir()),
            key=lambda f: f.parent.parent.name,
        )
    except OSError:
        return False
    copies = [c for c in copies if c.is_file()]
    if not copies:
        return False
    last = copies[-1]
    try:
        if last.stat().st_mtime < since:
            return False
        data = last.read_bytes()
        mine = game.run_profile / "modsettings.lsx"
        if mine.is_file() and mine.read_bytes() == data:
            return False
        write(mine, data.decode("utf-8", "replace"), mine.parent / "modsettings-backups")
    except OSError as e:
        log_warning(f"couldn't take back the game's modsettings.lsx: {e}")
        return False
    log_info(f"the load order the game changed is the profile's now ({mine.parent.name})")
    return True


def _free_mod_name(organizer, name: str) -> str:
    mods = organizer.modList()
    if mods.getMod(name) is None and not (Path(organizer.modsPath()) / name).exists():
        return name
    n = 2
    while True:
        candidate = f"{name} ({n})"
        if mods.getMod(candidate) is None and not (Path(organizer.modsPath()) / candidate).exists():
            return candidate
        n += 1


_BAD_NAME_CHARS = re.compile(r'[<>:"/\\|?*\x00-\x1f]')


def clean_mod_name(name: str) -> str:
    """A name a mod folder can have: no characters Windows refuses, no dots
    or spaces at the end, not too long."""
    name = _BAD_NAME_CHARS.sub("", name).strip()[:100]
    return name.rstrip(". ")


def pak_module(pak: Path) -> dict:
    """The module the pak's meta.lsx describes; empty when it has none or
    can't be read."""
    try:
        from .paks import read_pak

        return read_pak(pak, None).get("module") or {}
    except Exception:  # noqa: BLE001 - nothing known then
        return {}


def pak_title(pak: Path, module: dict | None = None) -> str:
    """The mod's own name (its meta.lsx), or the pak's file name without
    the suffix when the pak has none or can't be read."""
    if module is None:
        module = pak_module(pak)
    return clean_mod_name(str(module.get("name", ""))) or pak.stem


def write_mod_info(mod_folder: Path, module: dict, remote: dict | None = None) -> None:
    """What the pak says of itself into the new mod's meta.ini, where MO2
    reads it at the next refresh: the version, the author in the notes
    column and the description in the mod's notes. Written before MO2
    changes anything of the mod, so nothing it holds is written over it."""
    from PyQt6.QtCore import QSettings

    from .paks import version64_text

    meta = QSettings(str(mod_folder / "meta.ini"), QSettings.Format.IniFormat)
    version = int(module.get("version64") or 0)
    if version > 0:
        meta.setValue("version", version64_text(version))
    remote = remote or {}
    author = str(module.get("author") or remote.get("author") or "").strip()
    if remote.get("url"):
        meta.setValue("url", remote["url"])
        meta.setValue("hasCustomURL", True)
    meta.setValue(
        "comments",
        tr("mod.io, by {0}").format(author) if author else tr("mod.io"),
    )
    description = str(module.get("description") or remote.get("summary") or "").strip()
    if description:
        meta.setValue("notes", description)
    meta.sync()


def _mod_with_pak(organizer, pak_name: str) -> str | None:
    """The mod that already holds a pak of this name at its top (one made
    from the game's mod manager before): the game downloaded it again (an
    update, or the mod was off and the game wanted it back)."""
    try:
        mods = organizer.modList()
        for name in mods.allModsByProfilePriority():
            mod = mods.getMod(name)
            if mod is None or mod.isOverwrite() or mod.isSeparator():
                continue
            if (Path(mod.absolutePath()) / pak_name).is_file():
                return name
    except Exception as e:  # noqa: BLE001 - a new mod then
        log_warning(f"couldn't look for the mods' paks: {e}")
    return None


def _set_version(organizer, name: str, module: dict) -> None:
    """The mod's version from its new pak (an update from the game's mod
    manager), which also takes mod.io's update arrow away."""
    version = int(module.get("version64") or 0)
    mod = organizer.modList().getMod(name)
    if version <= 0 or mod is None:
        return
    try:
        import mobase

        from .paks import version64_text

        mod.setVersion(mobase.VersionInfo(version64_text(version)))
    except Exception as e:  # noqa: BLE001 - the pak is there all the same
        log_warning(f"couldn't give {name} its new version: {e}")


def import_paks(
    organizer, paks: list[Path], guessed: Callable[[str], object], modio_key: str = "",
    fetch=None,
) -> list[str]:
    """Each pak into a new mod named as the mod is, active in the profile; a
    pak a mod already holds (downloaded again) replaces that mod's. With the
    user's mod.io key, the mod's page, summary and category come from mod.io."""
    from .modio import lookup

    made: list[str] = []
    modules = {pak: pak_module(pak) for pak in paks}
    found = lookup(
        modio_key,
        [(int(m.get("publish_handle") or 0), str(m.get("name") or "")) for m in modules.values()],
        fetch,
    )
    remote = {pak: found.get(i) for i, pak in enumerate(paks)}
    categories: dict[str, str] = {}
    for pak in paks:
        owner = _mod_with_pak(organizer, pak.name)
        if owner is not None:
            dest = Path(organizer.modList().getMod(owner).absolutePath()) / pak.name
            try:
                shutil.move(str(pak), str(dest))
            except OSError as e:
                log_warning(f"couldn't update the mod {owner} with {pak.name}: {e}")
                continue
            log_info(f"the game downloaded {pak.name} again; the mod {owner} has it now")
            _set_version(organizer, owner, modules[pak])
            made.append(owner)
            continue
        module = modules[pak]
        info = remote.get(pak)
        name = _free_mod_name(organizer, pak_title(pak, module))
        mod = organizer.createMod(guessed(name))
        if mod is None:
            log_warning(f"couldn't make a mod for {pak.name}; it stays in Overwrite")
            continue
        dest = Path(mod.absolutePath()) / pak.name
        try:
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.move(str(pak), str(dest))
        except OSError as e:
            log_warning(f"couldn't move {pak.name} into the mod {mod.name()}: {e}")
            continue
        try:
            write_mod_info(Path(mod.absolutePath()), module, info)
        except Exception as e:  # noqa: BLE001 - the mod is there all the same
            log_warning(f"couldn't write what {pak.name} says of itself: {e}")
        made.append(mod.name())
        if info and info.get("category"):
            categories[mod.name()] = info["category"]
    if made:
        # the profile knows a new mod only after the refresh: activated
        # before it, the mod stayed inactive
        organizer.refresh()
        for name in made:
            if not organizer.modList().setActive(name, True):
                log_warning(f"couldn't activate the mod {name}; activate it in the mod list")
        # a category only on the mod MO2 read after the refresh: it saves it
        for name, category in categories.items():
            mod = organizer.modList().getMod(name)
            if mod is not None:
                try:
                    mod.addCategory(category)
                except Exception as e:  # noqa: BLE001 - the mod is there all the same
                    log_warning(f"couldn't give {name} the category {category}: {e}")
        log_info(
            "the game's mod manager installed paks; they are mods of the profile now: "
            + ", ".join(made)
        )
    return made


def deployment_in_place(game) -> bool:
    try:
        from .deploy import state_dir

        return (state_dir(game) / "journal.jsonl").exists()
    except Exception:  # noqa: BLE001
        return False


def after_game(game, organizer, since: float, schedule: Callable[[int, Callable[[], None]], None],
               guessed: Callable[[str], object], waited: float = 0.0) -> None:
    """The SE's errors now; the game's paks once they are in Overwrite (a
    real deployment given back), checked again every few seconds until then."""
    if waited == 0.0:
        report_se_errors(game, since)
        # an earlier start's import still pending (MO2 didn't see its
        # deployment given back): that one's paks come too
        pending = game.import_since
        if pending is not None and pending < since:
            since = pending
    if deployment_in_place(game):
        # kept for the next start too, in case MO2 closes first (it gives
        # the deployment back as it closes)
        game.import_since = since
        # the game may run long after MO2 stopped waiting for it (the
        # interface unlocked): checked less often then, never given up
        delay = _POLL_MS if waited < GIVE_BACK_WAIT_SECONDS else _SLOW_POLL_MS
        schedule(
            delay,
            lambda: after_game(game, organizer, since, schedule, guessed, waited + delay / 1000),
        )
        return
    finish_given_back(game, organizer, since, guessed)


def finish_given_back(
    game,
    organizer,
    since: float,
    guessed: Callable[[str], object],
    ask: Callable[[object, list[str]], tuple[str, bool]] | None = None,
) -> None:
    """Once the deployment of a start since `since` is given back: the load
    order the game wrote, then the paks its mod manager installed."""
    game.import_since = None
    try:
        take_back_collected(game, since)
    except Exception as e:  # noqa: BLE001 - the paks still come
        log_warning(f"after the deployment: {e}")
    if not game.setting("import_game_installed_mods"):
        return
    paks = new_paks(game.overwrite_path, since, workspace_pak_names(organizer, game.overwrite_path))
    if not paks:
        return
    action = str(game.setting(ACTION_SETTING) or "ask").strip().casefold()
    if action not in ACTIONS:
        action = "ask"
    if action == "ask":
        action, remember = (ask or ask_about_paks)(game, [pak_title(p) for p in paks])
        if remember and action in ACTIONS:
            try:
                game.set_setting(ACTION_SETTING, action)
            except Exception as e:  # noqa: BLE001 - asked again next time
                log_warning(f"couldn't keep the choice: {e}")
    if action == "add":
        import_paks(organizer, paks, guessed, str(game.setting(MODIO_KEY_SETTING) or ""))
    elif action == "remove":
        remove_paks(paks)
    else:
        log_info(
            "the game's mod manager installed paks; they stay in Overwrite: "
            + ", ".join(p.name for p in paks)
        )


# what is done with the paks the game's mod manager installed
ACTION_SETTING = "game_installed_mods_action"
ACTIONS = ("ask", "add", "overwrite", "remove")
# the user's own read-only mod.io API key
MODIO_KEY_SETTING = "modio_api_key"


def _to_trash(path: Path) -> bool:
    from PyQt6.QtCore import QFile

    return bool(QFile.moveToTrash(str(path)))


def remove_paks(paks: list[Path]) -> None:
    """To the Recycle Bin (deleted when there is none): the game is left as
    it was before it ran."""
    gone: list[str] = []
    for pak in paks:
        try:
            if not _to_trash(pak):
                pak.unlink()
            gone.append(pak.name)
        except OSError as e:
            log_warning(f"couldn't remove {pak.name}: {e}")
    if gone:
        log_info("the game's mod manager installed paks; removed: " + ", ".join(gone))


def ask_about_paks(game, titles: list[str]) -> tuple[str, bool]:
    """What to do with the mods the game installed: (action, remember)."""
    from PyQt6.QtWidgets import QCheckBox, QMessageBox

    box = QMessageBox(getattr(game, "main_window", None))
    box.setIcon(QMessageBox.Icon.Question)
    box.setWindowTitle(tr("Mods installed by the game"))
    shown = titles[:15]
    more = len(titles) - len(shown)
    text = "\n".join(f"• {t}" for t in shown)
    if more > 0:
        text += "\n" + tr("and {0} more").format(more)
    box.setText(tr("The game's mod manager installed these mods while it ran:") + "\n\n" + text)
    box.setInformativeText(
        tr(
            "Add them to the mod list to keep them in every start, leave them in "
            "Overwrite to decide later, or remove them so the game is as it was. "
            "A mod you are still subscribed to in the game may be downloaded again."
        )
    )
    add = box.addButton(tr("Add to the mod list"), QMessageBox.ButtonRole.AcceptRole)
    keep = box.addButton(tr("Leave in Overwrite"), QMessageBox.ButtonRole.RejectRole)
    remove = box.addButton(tr("Remove"), QMessageBox.ButtonRole.DestructiveRole)
    box.setDefaultButton(add)
    box.setEscapeButton(keep)
    remember = QCheckBox(tr("Do the same from now on (Settings > Plugins can change it)"))
    box.setCheckBox(remember)
    box.exec()
    clicked = box.clickedButton()
    action = "add" if clicked is add else "remove" if clicked is remove else "overwrite"
    return action, remember.isChecked()


def now() -> float:
    # a second of slack: some file systems keep times in whole seconds
    return time.time() - 1.0
