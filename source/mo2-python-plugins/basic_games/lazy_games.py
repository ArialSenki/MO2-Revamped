"""MO2 Revamped: game plugins that import their module only when needed.

Importing every games/game_*.py at each start cost ~190 ms, for one game the
instance uses. MO2 sets the QApplication property "revampedInstanceGame" to
the instance's game before it loads the plugins. With a games/manifest.json
(written when a release is built, by make_basic_games_manifest.py) the
module of that game is imported as before; every other game becomes a
ManifestGame: a BasicGame with the class attributes and the load-time answers
(name, version, settings, ...) its real class gave when the manifest was
written. That is all MO2 asks a game it doesn't manage for: the instance
window's game list, nxm links, the plugin list. Any other method the real
class overrides imports the module the first time it is called and hands the
call to a real object.

A module whose file doesn't match the manifest's hash, or that the manifest
doesn't list, is imported as before; so is everything when MO2 doesn't say
which game the instance has.
"""

from __future__ import annotations

import hashlib
import importlib
import json
import os
import re
import sys
import threading
from typing import Any

import mobase

from .basic_game import BasicGame, BasicGameMappings

MANIFEST_FORMAT = 1

# answered from the manifest: MO2 asks every game plugin for these when it
# loads them, and they don't depend on the game's folder
STATIC_GETTERS = (
    "name",
    "author",
    "description",
    "gameName",
    "gameShortName",
    "validShortNames",
    "gameNexusName",
    "nexusGameID",
    "nexusModOrganizerID",
)

# the BasicGame methods a stub always keeps for itself
OWN_METHODS = set(STATIC_GETTERS) | {
    "version",
    "settings",
    "init",
    "setGamePath",
    "setGameVariant",
    "gameDirectory",
    # MO2 calls it on every game at each start; the stub's waits for the path
    # to be read, and a class with its own asks the real object then
    "detectGame",
}


def instance_game() -> str | None:
    """The instance's game name MO2 passed, or None (unknown: load everything)."""
    try:
        from PyQt6.QtCore import QCoreApplication

        app = QCoreApplication.instance()
        value = app.property("revampedInstanceGame") if app is not None else None
    except Exception:
        return None
    return value if isinstance(value, str) and value else None


def file_hash(path: str) -> str:
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def read_manifest(games_dir: str) -> dict[str, Any] | None:
    path = os.path.join(games_dir, "manifest.json")
    try:
        with open(path, encoding="utf-8") as f:
            manifest = json.load(f)
    except (OSError, ValueError):
        return None
    if not isinstance(manifest, dict) or manifest.get("format") != MANIFEST_FORMAT:
        return None
    # anything unexpected and the loader imports every game, as without one
    modules, tools = manifest.get("modules"), manifest.get("tools", {})
    if not isinstance(modules, dict) or not isinstance(tools, dict):
        return None
    for entry in modules.values():
        if not isinstance(entry, dict) or not isinstance(entry.get("sha256"), str):
            return None
        classes = entry.get("classes")
        if not isinstance(classes, list) or not all(
            isinstance(c, dict)
            and isinstance(c.get("class"), str)
            and isinstance(c.get("answers"), dict)
            and isinstance(c["answers"].get("gameName"), str)
            for c in classes
        ):
            return None
    for games in tools.values():
        if not isinstance(games, list) or not all(isinstance(g, str) for g in games):
            return None
    return manifest


def _setting(entry: list[Any]) -> mobase.PluginSetting:
    key, description, default = entry
    return mobase.PluginSetting(key, description, default)


class ManifestGame(BasicGame):
    """Base of the generated stubs; see make_stub_class."""

    _manifest_module: str = ""
    _manifest_class: str = ""
    _manifest_entry: dict[str, Any] = {}

    def __init__(self):
        self._fromName = self._manifest_class
        self._real_game: BasicGame | None = None
        self._stub_organizer: mobase.IOrganizer | None = None
        self._stub_variant: str | None = None
        # not BasicGame.__init__: its mappings (some 25 objects) are built the
        # first time something asks for one, which MO2 doesn't for a game it
        # doesn't manage
        mobase.IPluginGame.__init__(self)
        self._gamePath = ""

    @property
    def _mappings(self) -> BasicGameMappings:
        mappings = self.__dict__.get("_revamped_stub_mappings")
        if mappings is None:
            mappings = self.__dict__["_revamped_stub_mappings"] = BasicGameMappings(self)
        return mappings

    @_mappings.setter
    def _mappings(self, value: BasicGameMappings) -> None:
        self.__dict__["_revamped_stub_mappings"] = value

    # what the real class answered when the manifest was written
    def version(self) -> mobase.VersionInfo:
        return mobase.VersionInfo(self._manifest_entry["version"])

    def settings(self) -> list[mobase.PluginSetting]:
        return [_setting(s) for s in self._manifest_entry.get("settings", [])]

    def init(self, organizer: mobase.IOrganizer) -> bool:
        # the real init() registers what the game needs once it is managed;
        # this one isn't. BasicGame.init's own work (the saves feature, only
        # read for the managed game) waits for the real object, except a game
        # with an Origin watcher, which BasicGame hooks to every launch
        self._stub_organizer = organizer
        self._organizer = organizer
        result = True
        if "GameOriginWatcherExecutables" in self._manifest_entry.get("attributes", {}):
            result = BasicGame.init(self, organizer)
        # a game whose init() also has work in other games' instances (Elden
        # Ring puts back Steam saves an earlier launch hid) names a cheap
        # check: when it says so, the real plugin is loaded and its init() runs
        if _init_probe_says_so(self._manifest_entry.get("init_probe")):
            try:
                self._real()
            except Exception as error:
                print(f"{self._manifest_class}: its init() failed: {error}", file=sys.stderr)
        return result

    def setGamePath(self, path) -> None:
        # MO2 sets every game's path when it detects them, at each start: the
        # real class's own setGamePath (Elden Ring's fixes the letter case)
        # runs once the path is asked for, in gameDirectory()
        BasicGame.setGamePath(self, path)
        if self._real_game is not None:
            self._real_game.setGamePath(path)

    def gameDirectory(self):
        if "setGamePath" in self._manifest_entry.get("overrides", []) and self._gamePath:
            real = self._real_or_none()
            if real is not None:
                return real.gameDirectory()
        return BasicGame.gameDirectory(self)

    def _detect_game_now(self) -> None:
        # a class with its own detectGame() (Black & White 2 reads a shortcut)
        # answers through the real object, at the time the path is first read
        if "detectGame" in self._manifest_entry.get("overrides", []):
            real = self._real_or_none()
            if real is None:
                BasicGame._detect_game_now(self)
                return
            real.detectGame()
            path = real._gamePath
            if path:
                BasicGame.setGamePath(self, path)
            return
        BasicGame._detect_game_now(self)

    def setGameVariant(self, variant: str) -> None:
        self._stub_variant = variant
        BasicGame.setGameVariant(self, variant)
        if self._real_game is not None:
            self._real_game.setGameVariant(variant)

    def _real(self) -> BasicGame:
        # MO2 Revamped: made once, even when two threads first ask together
        # (two would each run init() and register the game's features twice)
        # only a finished one is taken without the lock: the class's own
        # detectGame() runs with the object already set (see _make_real)
        if self.__dict__.get("_real_ready"):
            return self._real_game
        with _real_lock, _holding_locks():
            real = self._make_real()
        # a store error met while the real game was made, shown with no lock
        _report_store_errors()
        return real

    def _real_or_none(self) -> BasicGame | None:
        """The real game, or None when its module can't be loaded (or its
        init() fails). MO2 Revamped: imported at the start, such a module is
        left out with a message; loaded on demand, its error reached MO2 from
        every call handed to it. The stub then answers as a plain BasicGame
        with the class's attributes, and the error is printed once."""
        if self.__dict__.get("_real_failed"):
            return None
        try:
            return self._real()
        except Exception as error:
            self.__dict__["_real_failed"] = True
            print(
                f"basic_games: {self._manifest_module} couldn't be loaded for "
                f"{self._manifest_class}: {error!r}",
                file=sys.stderr,
            )
            return None

    def _make_real(self) -> BasicGame:
        if self._real_game is None:
            module = importlib.import_module(self._manifest_module, __package__)
            real = getattr(module, self._manifest_class)()
            if self._stub_organizer is not None:
                real.init(self._stub_organizer)
            if "detectGame" in self._manifest_entry.get("overrides", []) and self.__dict__.get(
                "_revamped_detect_pending"
            ):
                # the detection MO2 asked for, by the class's own detectGame()
                self.__dict__["_revamped_detect_pending"] = False
                self._real_game = real
                real.detectGame()
                if real._gamePath:
                    BasicGame.setGamePath(self, real._gamePath)
            else:
                # a pending detection of the stub's runs here, before there is
                # a real object to hand the path to twice
                path = self._gamePath
                if path:
                    real.setGamePath(path)
            if self._stub_variant is not None:
                real.setGameVariant(self._stub_variant)
            self._real_game = real
            self.__dict__["_real_ready"] = True
        return self._real_game


# the path detection's lock (basic_game._detect_lock): a detection can build
# the real game and the real game's detectGame() can read a path, so one lock
# for both, never two taken in opposite orders
from .basic_game import _detect_lock as _real_lock  # noqa: E402
from .basic_game import _holding_locks, _report_store_errors  # noqa: E402

# MO2 Revamped: a check inside basic_games' own games package, nothing else
# (the manifest is a file: "os:abort" would call any function)
_INIT_PROBE = re.compile(r"\.games(\.[A-Za-z_][A-Za-z0-9_]*)+:[A-Za-z_][A-Za-z0-9_]*")


def _init_probe_says_so(probe: Any) -> bool:
    """"module:function" (module relative to basic_games), called with no
    arguments; False when there is none or it fails."""
    if not isinstance(probe, str) or ":" not in probe:
        return False
    if _INIT_PROBE.fullmatch(probe) is None:
        print(f"basic_games: the init check {probe} isn't one of basic_games' games; ignored",
              file=sys.stderr)
        # unsure: the real init() decides
        return True
    module_name, function = probe.split(":", 1)
    try:
        return bool(getattr(importlib.import_module(module_name, __package__), function)())
    except Exception as error:
        print(f"basic_games: the init check {probe} failed: {error}", file=sys.stderr)
        # unsure: the real init() decides
        return True


def _forward(name: str):
    def method(self, *args, **kwargs):
        real = self._real_or_none()
        if real is None and hasattr(BasicGame, name):
            return getattr(BasicGame, name)(self, *args, **kwargs)
        return getattr(real if real is not None else self._real(), name)(*args, **kwargs)

    method.__name__ = name
    return method


def _answer(value: Any):
    def method(self):
        return value

    return method


def make_stub_class(module_name: str, entry: dict[str, Any]) -> type:
    attributes: dict[str, Any] = dict(entry.get("attributes", {}))
    attributes.update(
        _manifest_module=module_name,
        _manifest_class=entry["class"],
        _manifest_entry=entry,
    )
    for getter in STATIC_GETTERS:
        # a translated description is BasicGame's own (DescriptionContext)
        if getter == "description" and "DescriptionContext" in attributes:
            continue
        if getter in entry.get("answers", {}):
            attributes[getter] = _answer(entry["answers"][getter])
    for name in entry.get("overrides", []):
        if name not in OWN_METHODS:
            attributes[name] = _forward(name)
    return type(entry["class"], (ManifestGame,), attributes)
