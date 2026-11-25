"""basic_games' package entry (createPlugins over a folder of games, with and
without the manifest), the .ini games, and the small helpers."""

from __future__ import annotations

import io
import json
import shutil
import sys
import tempfile
import textwrap
import unittest
from contextlib import redirect_stderr
from pathlib import Path
from unittest import mock

import mobase
from PyQt6.QtCore import QCoreApplication, QDir

import basic_games
import basic_games.games
from basic_games import lazy_games
from basic_games.basic_features import utils
from basic_games.basic_features.basic_local_savegames import BasicLocalSavegames
from basic_games.basic_game import BasicGame
from basic_games.basic_game_ini import BasicIniGame

GOOD = textwrap.dedent(
    """
    from basic_games.basic_game import BasicGame

    class {cls}(BasicGame):
        Name = "{cls} Support"
        Author = "tests"
        Version = "1.0.0"
        GameName = "{cls}"
        GameShortName = "{cls}"
        GameBinary = "x.exe"
        GameDataPath = ""
    """
)


class Games(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="bg-pkg-"))
        self.games = self.tmp / "games"
        self.games.mkdir()
        (self.games / "__init__.py").write_text("")
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.saved_path = list(basic_games.games.__path__)
        basic_games.games.__path__.append(str(self.games))
        self.addCleanup(lambda: basic_games.games.__path__.__setitem__(slice(None), self.saved_path))
        patcher = mock.patch.object(basic_games, "__file__", str(self.tmp / "__init__.py"))
        patcher.start()
        self.addCleanup(patcher.stop)
        self.addCleanup(self.forget_modules)

    @staticmethod
    def forget_modules() -> None:
        for name in list(sys.modules):
            if name.startswith("basic_games.games.pkgt_") or name.startswith("basic_games.games.game_pkgt_"):
                sys.modules.pop(name)

    def write(self, name: str, text: str) -> Path:
        path = self.games / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        return path

    def create(self):
        err = io.StringIO()
        with redirect_stderr(err):
            plugins = basic_games.createPlugins()
        return plugins, err.getvalue()

    def test_plain_import(self) -> None:
        self.write("game_pkgt_a.py", GOOD.format(cls="PkgtA"))
        self.write("game_pkgt_broken.py", "raise ImportError('missing dll')")
        self.write("game_pkgt_boom.py", "raise RuntimeError('boom')")
        self.write(
            "game_pkgt_noinit.py",
            GOOD.format(cls="PkgtNoInit") + "    def __init__(self):\n        raise ValueError('no init')\n",
        )
        self.write("game_pkgt_z.py", GOOD.format(cls="PkgtZ"))
        plugins, err = self.create()
        names = sorted(type(p).__name__ for p in plugins)
        # each game once: a failed module does not repeat the previous one
        self.assertEqual(names, ["PkgtA", "PkgtZ"])
        self.assertIn("Failed to import module game_pkgt_broken.py: missing dll", err)
        self.assertIn("Failed to import module game_pkgt_boom.py: boom", err)
        self.assertIn("Failed to instantiate PkgtNoInit: no init", err)

    def test_first_module_failing(self) -> None:
        self.write("game_pkgt_0.py", "raise ImportError('first')")
        plugins, err = self.create()
        self.assertEqual(plugins, [])
        self.assertIn("first", err)

    def test_ini_games(self) -> None:
        ini = self.write(
            "pkgt é.ini",
            "[DEFAULT]\nName = Ini Support\nAuthor = tests\nVersion = 1.0.0\nGameName = Ini Game\n"
            "GameShortName = inigame\nGameBinary = ini.exe\nGameDataPath = Data\n",
        )
        plugins, _ = self.create()
        self.assertEqual([type(p) for p in plugins], [BasicIniGame])
        game = plugins[0]
        self.assertEqual(game.name(), "Ini Support")
        self.assertEqual(game._fromName, ini.name)
        self.assertEqual(game.gameName(), "Ini Game")

    def test_tools_of_a_game(self) -> None:
        self.write("pkgt_tool/__init__.py", "")
        self.write("pkgt_tool/plugins/__init__.py", "def createPlugins():\n    return ['tool']\n")
        self.write("pkgt_bad/__init__.py", "")
        self.write("pkgt_bad/plugins/__init__.py", "raise RuntimeError('tool broke')\n")
        plugins, err = self.create()
        self.assertEqual(plugins, ["tool"])
        self.assertIn("Failed to load .games.pkgt_bad.plugins: tool broke", err)

    def test_manifest(self) -> None:
        a = self.write("game_pkgt_a.py", GOOD.format(cls="PkgtA"))
        b = self.write("game_pkgt_b.py", GOOD.format(cls="PkgtB"))
        c = self.write("game_pkgt_c.py", GOOD.format(cls="PkgtC"))
        self.write("pkgt_t1/__init__.py", "")
        self.write("pkgt_t1/plugins/__init__.py", "def createPlugins():\n    return ['t1']\n")
        self.write("pkgt_t2/__init__.py", "")
        self.write("pkgt_t2/plugins/__init__.py", "def createPlugins():\n    return ['t2']\n")

        def entry(path: Path, cls: str):
            return {
                "sha256": lazy_games.file_hash(str(path)),
                "classes": [{"class": cls, "answers": {"gameName": cls}, "attributes": {}, "overrides": []}],
            }

        manifest = {
            "format": 1,
            "modules": {
                "game_pkgt_a.py": entry(a, "PkgtA"),
                "game_pkgt_b.py": entry(b, "PkgtB"),
                "game_pkgt_c.py": dict(entry(c, "PkgtC"), sha256="stale"),
            },
            "tools": {"pkgt_t1": ["PkgtA"], "pkgt_t2": ["Other"]},
        }
        (self.games / "manifest.json").write_text(json.dumps(manifest))
        app = QCoreApplication.instance()
        app.setProperty("revampedInstanceGame", "PkgtA")
        self.addCleanup(app.setProperty, "revampedInstanceGame", None)
        plugins, err = self.create()
        by = {type(p).__name__: p for p in plugins if isinstance(p, BasicGame)}
        # A is the instance's game: imported; B a stub; C changed since: imported
        self.assertFalse(hasattr(by["PkgtA"], "_manifest_class"))
        self.assertTrue(hasattr(by["PkgtB"], "_manifest_class"))
        self.assertFalse(hasattr(by["PkgtC"], "_manifest_class"))
        self.assertIn("t1", plugins)
        self.assertNotIn("t2", plugins)

    def test_manifest_stub_errors(self) -> None:
        a = self.write("game_pkgt_a.py", GOOD.format(cls="PkgtA"))
        manifest = {
            "format": 1,
            "modules": {
                "game_pkgt_a.py": {
                    "sha256": lazy_games.file_hash(str(a)),
                    "classes": [{"class": "PkgtA", "answers": {"gameName": "PkgtA"}}],
                }
            },
        }
        (self.games / "manifest.json").write_text(json.dumps(manifest))
        app = QCoreApplication.instance()
        app.setProperty("revampedInstanceGame", "Other")
        self.addCleanup(app.setProperty, "revampedInstanceGame", None)
        with mock.patch.object(lazy_games, "make_stub_class", side_effect=RuntimeError("stub")):
            plugins, err = self.create()
        # the stub failed: the module is imported instead
        self.assertEqual([type(p).__name__ for p in plugins], ["PkgtA"])
        self.assertIn("Failed to use the manifest for game_pkgt_a.py: stub", err)


class Helpers(unittest.TestCase):
    def test_root_builder_enabled(self) -> None:
        class Org:
            def __init__(self, on):
                self.on = on

            def isPluginEnabled(self, name):
                return name in self.on

        self.assertTrue(utils.root_builder_enabled(Org({"RootBuilder"})))
        self.assertTrue(utils.root_builder_enabled(Org({"Root Builder"})))
        self.assertFalse(utils.root_builder_enabled(Org(set())))

    def test_is_directory(self) -> None:
        tree = mobase.private.makeTree()
        tree.addDirectory("d")
        tree.addFile("f.txt")
        self.assertTrue(utils.is_directory(tree.find("d")))
        self.assertFalse(utils.is_directory(tree.find("f.txt")))

    def test_local_savegames(self) -> None:
        tmp = Path(tempfile.mkdtemp(prefix="bg-ls-"))
        self.addCleanup(shutil.rmtree, tmp, True)
        game_dir = tmp / "Game"
        game_dir.mkdir()

        class Game:
            def __init__(self, saves):
                self.saves = saves

            def savesDirectory(self):
                return QDir(str(self.saves))

            def gameDirectory(self):
                return QDir(str(game_dir))

        class Profile:
            def localSavesEnabled(self):
                return True

        # saves outside the game's folder: their parent is made
        outside = tmp / "Dokumente ü" / "Saves"
        local = BasicLocalSavegames(Game(outside))
        mapping = local.mappings(QDir(str(tmp / "profile")))[0]
        self.assertTrue(outside.parent.is_dir())
        self.assertEqual(Path(mapping.destination), outside)
        self.assertTrue(mapping.isDirectory and mapping.createTarget)
        self.assertTrue(local.prepareProfile(Profile()))
        # inside the game's folder: nothing made
        inside = game_dir / "deep" / "Saves"
        BasicLocalSavegames(Game(inside)).mappings(QDir(str(tmp / "profile")))
        self.assertFalse(inside.parent.exists())
        # a parent that can't be made (a file in the way) is no failure
        (tmp / "blocked").write_text("x")
        BasicLocalSavegames(Game(tmp / "blocked" / "Saves")).mappings(QDir(str(tmp / "profile")))


if __name__ == "__main__":
    unittest.main()
