"""What Tester mode notes from Python: MO2's own signals for the mod and
plugin lists, the end of each program run (a crash dump written, the Elden
Ring bridge's handled crashes), and what the managed game offers.

MO2's C++ side notes the rest (testerevents.cpp). Every callback returns at
once while no session is on.
"""

from __future__ import annotations

import tempfile
import time
from pathlib import Path

import mobase
from PyQt6.QtCore import QCoreApplication

from .events import EventLog


def session_active() -> bool:
    app = QCoreApplication.instance()
    return bool(app is not None and app.property("revampedTesterMode"))


def tester_directory() -> Path | None:
    app = QCoreApplication.instance()
    value = app.property("revampedTesterDir") if app is not None else None
    return Path(str(value)) if value else None


class SessionRecorder:
    def __init__(self, organizer: mobase.IOrganizer, log: EventLog):
        self._organizer = organizer
        self.log = log
        self._runs: dict[str, float] = {}
        self._hooked = False

    # --- setup ------------------------------------------------------------

    def hook(self) -> None:
        """MO2's callbacks can't be taken back: hooked once, they check the
        session themselves."""
        if self._hooked:
            return
        self._hooked = True
        o = self._organizer
        for connect in (
            lambda: o.modList().onModStateChanged(self._mods_changed),
            lambda: o.modList().onModMoved(self._mod_moved),
            lambda: o.pluginList().onPluginStateChanged(self._plugins_changed),
            lambda: o.pluginList().onPluginMoved(self._plugin_moved),
            lambda: o.onAboutToRun(self._about_to_run),
            lambda: o.onFinishedRun(self._finished_run),
            lambda: o.onProfileChanged(lambda _old, _new: self.note_capabilities()),
        ):
            try:
                connect()
            except Exception:
                # an older mobase without one of them: the rest still works
                pass

    def game(self) -> str:
        try:
            game = self._organizer.managedGame()
            return game.gameShortName() if game is not None else ""
        except Exception:
            return ""

    def record(self, feature: str, result: str, detail: str = "", ms: int | None = None) -> None:
        try:
            self.log.record(feature, result, detail, self.game(), ms)
        except Exception:
            pass

    def note_capabilities(self) -> None:
        """What the managed game offers (its checklist leaves out the rest)."""
        if not self.log.active():
            return
        caps = []
        try:
            features = self._organizer.gameFeatures()
            for name, feature in (
                ("plugins", getattr(mobase, "GamePlugins", None)),
                ("invalidation", getattr(mobase, "BSAInvalidation", None)),
                ("extender", getattr(mobase, "ScriptExtender", None)),
                ("localsaves", getattr(mobase, "LocalSavegames", None)),
                ("saveinfo", getattr(mobase, "SaveGameInfo", None)),
            ):
                if feature is not None and features.gameFeature(feature) is not None:
                    caps.append(name)
        except Exception:
            return
        # once per game and run unless they change (a profile switch asks again)
        key = (self.game().casefold(), ",".join(caps))
        if key == getattr(self, "_last_caps", None):
            return
        self._last_caps = key
        self.record("instance.capabilities", "info", ",".join(caps))

    # --- the lists ----------------------------------------------------------

    def _mods_changed(self, states) -> None:
        if not self.log.active():
            return
        try:
            enabled = sum(1 for s in states.values() if s & mobase.ModState.ACTIVE)
            self.record("mod.toggle", "ok",
                        f"{enabled} enabled, {len(states) - enabled} disabled")
        except Exception:
            pass

    def _mod_moved(self, name: str, old: int, new: int) -> None:
        if self.log.active():
            self.record("mod.move", "ok", f"priority {old} -> {new}")

    def _plugins_changed(self, states) -> None:
        if not self.log.active():
            return
        try:
            active = sum(1 for s in states.values() if s == mobase.PluginState.ACTIVE)
            self.record("plugins.toggle", "ok",
                        f"{active} enabled, {len(states) - active} disabled")
        except Exception:
            pass

    def _plugin_moved(self, name: str, old: int, new: int) -> None:
        if self.log.active():
            self.record("plugins.move", "ok", f"position {old} -> {new}")

    # --- runs ---------------------------------------------------------------

    def _about_to_run(self, path: str) -> bool:
        # must say yes whatever happens here: it would stop the program
        try:
            if self.log.active():
                self._runs[str(path).casefold()] = time.time()
        except Exception:
            pass
        return True

    def _finished_run(self, path: str, exit_code: int) -> None:
        if not self.log.active():
            return
        try:
            started = self._runs.pop(str(path).casefold(), None)
            if started is None:
                return
            name = Path(str(path)).name
            for dump in self._new_crash_dumps(started):
                self.record("game.crash", "failed",
                            f"{name}: a crash dump was written ({dump.name}, not included)")
            for line in self._bridge_crash_lines(started):
                self.record("game.crash_handled", "warning", f"{name}: {line}")
        except Exception:
            pass

    def _data_dirs(self) -> list[Path]:
        folders = []
        app = QCoreApplication.instance()
        data = app.property("dataPath") if app is not None else None
        if data:
            folders.append(Path(str(data)))
        try:
            base = Path(self._organizer.basePath())
            if base not in folders:
                folders.append(base)
        except Exception:
            pass
        return folders

    def _new_crash_dumps(self, since: float) -> list[Path]:
        found = []
        for folder in self._data_dirs():
            try:
                for dump in (folder / "crashDumps").glob("*.dmp"):
                    try:
                        if dump.stat().st_mtime >= since - 1:
                            found.append(dump)
                    except OSError:
                        continue
            except OSError:
                continue
        return found[:5]

    def _bridge_crash_lines(self, since: float) -> list[str]:
        """The Elden Ring bridge's lines about a crash it turned into a clean
        exit, from this run's log."""
        game = self.game().casefold()
        if game not in ("eldenring", "nightreign"):
            return []
        log = Path(tempfile.gettempdir()) / (
            "NightreignMO2Bridge.log" if game == "nightreign" else "EldenRingMO2Bridge.log")
        try:
            if log.stat().st_mtime < since - 1:
                return []
            with log.open("rb") as stream:
                stream.seek(max(0, log.stat().st_size - 256 * 1024))
                text = stream.read().decode("utf-8", errors="replace")
        except OSError:
            return []
        lines = [line.strip() for line in text.splitlines()
                 if "crash" in line.casefold() and "guard on" not in line.casefold()]
        return lines[-3:]
