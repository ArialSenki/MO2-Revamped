"""Every third-party game plugin basic_games ships, loaded from its file in
the repository and run through the calls MO2 makes: identity, init over a
fake organizer, executables, forced loads, saves, mod data checks. Nothing
touches a store or a real game folder."""

from __future__ import annotations

import importlib.util
import inspect
import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

import mobase
from unittest import mock

from PyQt6.QtCore import QDir, QStandardPaths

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
        # every folder a plugin may write to is under the temp folder
        home = base / "Hömé"
        env = {name: str(home / name) for name in ("APPDATA", "LOCALAPPDATA", "USERPROFILE", "PROGRAMDATA")}
        with mock.patch.dict(os.environ, env), mock.patch.object(
            QStandardPaths, "writableLocation", lambda location: str(home / "Documents")
        ):
            self.exercise_game(cls, base)

    def exercise_game(self, cls: type, base: Path) -> None:
        game = cls()
        organizer = Organizer(base / "instance")
        organizer.game = game
        gamedir = base / "Gäme ñ"
        (gamedir / "bin").mkdir(parents=True)
        organizer.game_dir = gamedir
        self.assertTrue(game.name() and game.author())
        self.assertTrue(game.gameName() and game.gameShortName())
        for getter in (
            game.version, game.description, game.gameIcon, game.validShortNames, game.nexusGameID,
            game.gameNexusName, game.iniFiles, game.getLauncherName, game.getSupportURL, game.settings,
            game.steamAPPId, game.gogAPPId, game.epicAPPId, game.eaDesktopContentId,
        ):
            getter()
        self.assertTrue(game.init(organizer))
        game.setGamePath(gamedir)
        game.isActive()
        profile = base / "profile"
        profile.mkdir()
        saves = Path(game.savesDirectory().absolutePath() or str(base / "saves"))
        extension = game._mappings.savegameExtension.get()
        for folder in (saves, Path(game.documentsDirectory().absolutePath() or str(base / "docs")),
                       Path(game.dataDirectory().absolutePath())):
            folder.mkdir(parents=True, exist_ok=True)
        for name in (f"slot1.{extension}", f"Slot 2 ü.{extension}", "slot3/save.sav", "slot3/screenshot.jpg"):
            target = saves / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(b"x" * 64)
        calls = [
            game.executables,
            game.executableForcedLoads,
            game.isInstalled,
            game.gameDirectory,
            game.dataDirectory,
            game.documentsDirectory,
            game.savesDirectory,
            game.gameVersion,
            lambda: game.looksValid(QDir(str(gamedir))),
            lambda: [save.allFiles() or save.getName() for save in game.listSaves(QDir(str(saves)))],
            lambda: game.initializeProfile(QDir(str(profile)), mobase.ProfileSetting.CONFIGURATION),
            lambda: game.initializeProfile(QDir(str(profile)), mobase.ProfileSetting.MODS | mobase.ProfileSetting.SAVEGAMES),
        ]
        for call in calls:
            try:
                call()
            except Exception as error:
                self.fail(f"{cls.__name__}: {error!r}")
        for feature in organizer._features.features:
            if isinstance(feature, mobase.ModDataChecker):
                self.check_tree_bank(feature)

    def check_tree_bank(self, checker) -> None:
        for paths in TREES:
            tree = make_tree(paths)
            status = checker.dataLooksValid(tree)
            if status == mobase.ModDataChecker.FIXABLE:
                checker.fix(make_tree(paths))


TREES = [
    [],
    ["readme.txt"],
    ["Data/a.bin"],
    ["a.pak"],
    ["~mods/a.pak", "Paks/a.pak", "LogicMods/b.pak"],
    ["Mods/m/x.dll"],
    ["a.dsres", "a.ds2res", "b.dsmap", "b.ds2map"],
    ["Resources/a.dsres", "Maps/m.dsmap", "Bits/x.gas"],
    ["Mod/SubModule.xml", "Mod/bin/x.dll"],
    ["BepInEx/plugins/a.dll", "x/y.dll"],
    ["plugins/a.dll", "patchers/p.dll", "CustomCraft3/x.dll"],
    ["a.dll"],
    ["scripts/a.pex", "a.esp", "textures/a.dds"],
    ["mod.json", "mod.xml", "ModInfo.xml", "info.json"],
    ["Mods/a/b.txt", "gamedata/configs/x.ltx", "gamedata/meshes/m.ogf", "appdata/user.ltx"],
    ["data/x.lua", "bin/x.exe", "x.bsa", "x.ini", "x.cfg"],
    ["mods/Mod/Mod.pak", "Mod/Mod.pak", "Mod.pak", "x.zip", "x.bundle", "x.unity3d"],
    ["Win64/x.dll", "ue4ss/Mods/m/scripts/main.lua", "~mods", "Content/Paks/x.pak"],
    ["x/y/z/deep.bin", "x.xml", "a.json", "Binaries/x.exe", "lib/x.so"],
    ["Documents/x.sav", "Saves/x.sav", "Config/x.ini", "Textures/x.dds", "Meshes/x.nif"],
]


if __name__ == "__main__":
    unittest.main()
