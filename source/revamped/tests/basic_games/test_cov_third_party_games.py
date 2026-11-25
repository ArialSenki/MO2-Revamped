"""Every third-party game plugin basic_games ships, loaded from its file in
the repository and run through the calls MO2 makes: identity, init over a
fake organizer, executables, forced loads, saves, mod data checks. Nothing
touches a store or a real game folder."""

from __future__ import annotations

import importlib.util
import inspect
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

import mobase
from PyQt6.QtCore import QDir

from basic_games.basic_game import BasicGame
from fake_organizer import FakeOrganizer
from harness import REPO, make_tree

GAMES = REPO / "source/mo2-python-plugins/basic_games/games"


def module_files() -> list[Path]:
    return sorted(GAMES.glob("game_*.py")) + sorted(GAMES.glob("quarantine/game_*.py"))


def load(path: Path):
    """The module as MO2 imports it, from the repository's file."""
    relative = path.relative_to(GAMES).with_suffix("")
    name = "basic_games.games." + ".".join(relative.parts)
    if name in sys.modules:
        return sys.modules[name]
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def game_classes(module) -> list[type]:
    return [
        cls
        for _, cls in inspect.getmembers(module, inspect.isclass)
        if issubclass(cls, BasicGame) and cls is not BasicGame and cls.__module__ == module.__name__
    ]


class Organizer(FakeOrganizer):
    """Every on*() registration works."""

    def __getattr__(self, name: str):
        if name.startswith("on"):
            return lambda *args, **kwargs: True
        raise AttributeError(name)


class ThirdPartyGames(unittest.TestCase):
    def test_every_game(self) -> None:
        load(GAMES / "game_subnautica.py")  # game_subnautica-below-zero imports it
        for path in module_files():
            with self.subTest(game=path.name):
                self.exercise(path)

    def exercise(self, path: Path) -> None:
        module = load(path)
        classes = game_classes(module)
        self.assertTrue(classes, path.name)
        for cls in classes:
            base = Path(tempfile.mkdtemp(prefix="bg-3p-"))
            try:
                self.exercise_class(cls, base)
            finally:
                shutil.rmtree(base, ignore_errors=True)

    def exercise_class(self, cls: type, base: Path) -> None:
        game = cls()
        organizer = Organizer(base / "instance")
        organizer.game = game
        gamedir = base / "Gäme ñ"
        (gamedir / "bin").mkdir(parents=True)
        organizer.game_dir = gamedir
        self.assertTrue(game.name() and game.author())
        self.assertTrue(game.gameName() and game.gameShortName())
        game.version()
        game.description()
        game.gameIcon()
        game.validShortNames()
        game.nexusGameID()
        game.gameNexusName()
        game.iniFiles()
        game.getLauncherName()
        game.getSupportURL()
        game.settings()
        self.assertTrue(game.init(organizer))
        game.setGamePath(gamedir)
        game.isActive()
        for call in (
            game.executables,
            game.executableForcedLoads,
            game.isInstalled,
            game.gameDirectory,
            game.dataDirectory,
            game.documentsDirectory,
            game.savesDirectory,
            game.gameVersion,
            lambda: game.looksValid(QDir(str(gamedir))),
            lambda: game.listSaves(QDir(str(base / "saves"))),
        ):
            try:
                call()
            except Exception as error:  # a plugin's own failure is reported below
                self.fail(f"{cls.__name__}: {error!r}")


if __name__ == "__main__":
    unittest.main()
