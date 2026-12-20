"""Shared by the tests of the third-party games: a module loader that reads the
repository's file, an organizer that accepts every callback registration, and
a game made over a temp folder with every user folder redirected there."""

from __future__ import annotations

import contextlib
import importlib.util
import inspect
import os
import shutil
import sys
import tempfile
from pathlib import Path
from unittest import mock

from PyQt6.QtCore import QStandardPaths

from basic_games.basic_game import BasicGame
from fake_organizer import FakeOrganizer
from harness import REPO

GAMES = REPO / "source/mo2-python-plugins/basic_games/games"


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


def load_named(name: str):
    return load(GAMES / f"{name}.py")


def game_classes(module) -> list[type]:
    return [
        cls
        for _, cls in inspect.getmembers(module, inspect.isclass)
        if issubclass(cls, BasicGame) and cls is not BasicGame and cls.__module__ == module.__name__
    ]


class Organizer(FakeOrganizer):
    """Every on*() registration works; directories and files come from the
    folders the test made."""

    def __getattr__(self, name: str):
        if name.startswith("on"):
            return lambda *args, **kwargs: True
        raise AttributeError(name)


class Rig:
    """A game over a temp folder; use as a context manager."""

    def __init__(self, cls: type, init: bool = True):
        self.cls = cls
        self.base = Path(tempfile.mkdtemp(prefix="bg-game-"))
        self.home = self.base / "Hömé"
        self.documents = self.home / "Documents"
        self.gamedir = self.base / "Gäme ñ"
        self.gamedir.mkdir(parents=True)
        self.stack = contextlib.ExitStack()
        env = {name: str(self.home / name) for name in ("APPDATA", "LOCALAPPDATA", "USERPROFILE", "PROGRAMDATA")}
        self.stack.enter_context(mock.patch.dict(os.environ, env))
        self.stack.enter_context(
            mock.patch.object(QStandardPaths, "writableLocation", lambda location: str(self.documents))
        )
        self.game = cls()
        self.organizer = Organizer(self.base / "instance")
        self.organizer.game = self.game
        self.organizer.game_dir = self.gamedir
        if init:
            assert self.game.init(self.organizer)
        self.game.setGamePath(self.gamedir)

    def __enter__(self) -> "Rig":
        return self

    def __exit__(self, *exc) -> None:
        self.stack.close()
        shutil.rmtree(self.base, ignore_errors=True)

    def feature(self, kind: type):
        found = [f for f in self.organizer._features.features if isinstance(f, kind)]
        assert found, kind
        return found[-1]

    def touch(self, relative: str, data: bytes = b"x", root: Path | None = None) -> Path:
        path = (root or self.gamedir) / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return path
