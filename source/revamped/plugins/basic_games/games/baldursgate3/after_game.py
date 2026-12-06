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
import re
import shutil
import time
from pathlib import Path
from typing import Callable

from .util import log_debug, log_info, log_warning

# lines of the Script Extender's logs that are errors
_ERROR_RE = re.compile(
    r"\[(?:E|ERROR|Error)\]|^\s*(?:\[[^\]]*\]\s*)*(?:ERROR|Error)\b|\bLua error\b|"
    r"\berror loading\b|\bstack traceback\b"
)
ERRORS_SHOWN = 15
# how long the plugin waits for a real deployment to be given back
GIVE_BACK_WAIT_SECONDS = 120
_POLL_MS = 5000


def se_log_folders(docs: Path, game_dir: Path) -> list[Path]:
    """Where the Script Extender writes its logs: its documents folder's
    LogFiles and Logs, and the LogDirectory its ScriptExtenderSettings.json
    (in bin) names."""
    folders = [docs / "Script Extender" / "LogFiles", docs / "Script Extender" / "Logs"]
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
        try:
            logs = sorted(
                (p for p in folder.rglob("*") if p.is_file() and p.suffix.casefold() in (".log", ".txt")),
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
    errors = se_errors(se_log_folders(docs, game_dir), since)
    game.se_errors = errors
    if errors:
        shown = errors[:ERRORS_SHOWN]
        more = len(errors) - len(shown)
        log_warning(
            f"the Script Extender logged {len(errors)} errors on this start (its log "
            "folder is in the game's documents folder, Script Extender):\n  "
            + "\n  ".join(shown)
            + (f"\n  and {more} more" if more > 0 else "")
        )
    return errors


def new_paks(overwrite: Path, since: float) -> list[Path]:
    folder = overwrite / "Mods"
    try:
        return sorted(
            p for p in folder.glob("*.pak") if p.is_file() and p.stat().st_mtime >= since
        )
    except OSError:
        return []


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


def import_paks(organizer, paks: list[Path], guessed: Callable[[str], object]) -> list[str]:
    """Each pak into a new mod of its name, active in the profile."""
    made: list[str] = []
    for pak in paks:
        name = _free_mod_name(organizer, pak.stem)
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
        organizer.modList().setActive(mod.name(), True)
        made.append(mod.name())
    if made:
        log_info(
            "the game's mod manager installed paks; they are mods of the profile now: "
            + ", ".join(made)
        )
        organizer.refresh()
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
    if deployment_in_place(game):
        # kept for the next start too, in case MO2 closes first (it gives
        # the deployment back as it closes)
        game.import_since = since
        if waited >= GIVE_BACK_WAIT_SECONDS:
            log_debug("the deployment is still in place; the game's paks are imported later")
            return
        schedule(
            _POLL_MS,
            lambda: after_game(game, organizer, since, schedule, guessed, waited + _POLL_MS / 1000),
        )
        return
    game.import_since = None
    if not game.setting("import_game_installed_mods"):
        return
    paks = new_paks(game.overwrite_path, since)
    if paks:
        import_paks(organizer, paks, guessed)


def now() -> float:
    # a second of slack: some file systems keep times in whole seconds
    return time.time() - 1.0
