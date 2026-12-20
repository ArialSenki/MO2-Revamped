"""The store finders (Steam, GOG, Epic, Legendary, Origin, EA Desktop) over
folders made by the tests, with the registry and the environment replaced:
good files, broken files, missing ones, Unicode paths."""

from __future__ import annotations

import contextlib
import io
import json
import os
import shutil
import tempfile
import unittest
from contextlib import redirect_stderr
from pathlib import Path
from unittest import mock

from basic_games import eadesktop_utils, epic_utils, gog_utils, origin_utils, steam_utils


class Tmp(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="bg-store-"))
        self.addCleanup(shutil.rmtree, self.tmp, True)

    def quiet(self, call):
        err = io.StringIO()
        with redirect_stderr(err):
            result = call()
        return result, err.getvalue()


class FakeKey:
    """A registry key: subkeys and values."""

    def __init__(self, values=None, subkeys=None):
        self.values = values or {}
        self.subkeys = subkeys or {}

    def __enter__(self):
        return self

    def __exit__(self, *_):
        return False


def registry(tree: dict):
    """winreg patched with {path: FakeKey}; a path not in it is not found."""

    def open_key(root, path):
        if path not in tree:
            raise FileNotFoundError(path)
        return tree[path]

    def query_value(key, name):
        if name not in key.values:
            raise FileNotFoundError(name)
        return key.values[name], 1

    return (
        mock.patch("winreg.OpenKey", open_key),
        mock.patch("winreg.QueryValueEx", query_value),
        mock.patch("winreg.QueryInfoKey", lambda key: (len(key.subkeys), 0, 0)),
        mock.patch("winreg.EnumKey", lambda key, i: list(key.subkeys)[i]),
    )


def patched(tree: dict):
    stack = contextlib.ExitStack()
    for patcher in registry(tree):
        stack.enter_context(patcher)
    return stack


class Steam(Tmp):
    def manifest(self, library: Path, appid: str, installdir: str, text: str | None = None) -> None:
        apps = library / "steamapps"
        apps.mkdir(parents=True, exist_ok=True)
        (apps / f"appmanifest_{appid}.acf").write_text(
            text
            if text is not None
            else f'"AppState"\n{{\n\t"appid"\t"{appid}"\n\t"installdir"\t"{installdir}"\n}}\n',
            encoding="utf-8",
        )

    def test_library_folder_reads_manifests(self) -> None:
        lib = self.tmp / "Bibliothek ü"
        self.manifest(lib, "10", "Game Ten")
        self.manifest(lib, "11", "x", '"Other"\n{\n}\n')  # no AppState
        self.manifest(lib, "12", "x", '"AppState"\n{\n\t"appid"\t"12"\n}\n')  # no installdir
        self.manifest(lib, "13", "x", '"AppState"\n{\n\t"appid" "13"\n')  # unbalanced
        folder, err = self.quiet(lambda: steam_utils.LibraryFolder(lib))
        self.assertEqual([g.appid for g in folder.games], ["10"])
        self.assertIn("Unable to read application state", err)
        self.assertIn("Unable to read application ID or installation folder", err)
        self.assertIn("Unable to parse file", err)
        self.assertIn("LibraryFolder at", str(folder))
        self.assertEqual(repr(folder), str(folder))
        game = folder.games[0]
        self.assertEqual(str(game), "10 (Game Ten)")
        self.assertEqual(repr(game), "10 (Game Ten)")
        # a folder with no steamapps
        self.assertEqual(steam_utils.LibraryFolder(self.tmp / "none").games, [])

    def test_parse_library_info(self) -> None:
        good = self.tmp / "lib1"
        old = self.tmp / "lib2"
        self.manifest(good, "1", "One")
        self.manifest(old, "2", "Two")
        new_format = self.tmp / "new.vdf"
        new_format.write_text(
            '"libraryfolders"\n{\n"0"\n{\n"path" "%s"\n}\n"contentstatsid" "123"\n}\n' % str(good).replace("\\", "\\\\"),
            encoding="utf-8",
        )
        folders = steam_utils.parse_library_info(new_format)
        self.assertEqual([str(f.path) for f in folders], [str(good)])
        old_format = self.tmp / "old.vdf"
        old_format.write_text(
            '"LibraryFolders"\n{\n"TimeNextStatsReport" "99"\n"1" "%s"\n}\n' % str(old).replace("\\", "\\\\"),
            encoding="utf-8",
        )
        self.assertEqual([f.games[0].appid for f in steam_utils.parse_library_info(old_format)], ["2"])
        unknown = self.tmp / "unknown.vdf"
        unknown.write_text('"Other"\n{\n}\n', encoding="utf-8")
        with self.assertRaises(ValueError):
            steam_utils.parse_library_info(unknown)
        with self.assertRaises(FileNotFoundError):
            steam_utils.parse_library_info(self.tmp / "missing.vdf")
        # a library that can't be read is reported, the others still listed
        with mock.patch.object(steam_utils, "LibraryFolder", side_effect=[OSError("denied"), mock.DEFAULT]):
            both = self.tmp / "both.vdf"
            both.write_text('"libraryfolders"\n{\n"0"\n{\n"path" "a"\n}\n"1"\n{\n"path" "b"\n}\n}\n', encoding="utf-8")
            _, err = self.quiet(lambda: steam_utils.parse_library_info(both))
        self.assertIn("Failed to read steam library from \"a\"", err)

    def test_find_steam_path(self) -> None:
        with patched({"Software\\Valve\\Steam": FakeKey({"SteamExe": "d:/Steam Ü/steam.exe"})}):
            self.assertEqual(steam_utils.find_steam_path(), Path("d:\\Steam Ü"))
        with patched({}):
            self.assertIsNone(steam_utils.find_steam_path())

    def test_find_games(self) -> None:
        steam = self.tmp / "Steam"
        extra = self.tmp / "Extra"
        self.manifest(steam, "7", "Seven")
        self.manifest(extra, "8", "Eight")
        (steam / "steamapps" / "libraryfolders.vdf").write_text(
            '"libraryfolders"\n{\n"0"\n{\n"path" "%s"\n}\n}\n' % str(extra).replace("\\", "\\\\"),
            encoding="utf-8",
        )
        tree = {"Software\\Valve\\Steam": FakeKey({"SteamExe": str(steam / "steam.exe")})}
        with patched(tree):
            games = steam_utils.find_games()
        self.assertEqual(games["7"], steam / "steamapps" / "common" / "Seven")
        self.assertEqual(games["8"], extra / "steamapps" / "common" / "Eight")
        # no libraryfolders.vdf: nothing found
        (steam / "steamapps" / "libraryfolders.vdf").unlink()
        with patched(tree):
            self.assertEqual(steam_utils.find_games(), {})
        # no Steam
        with patched({}):
            self.assertEqual(steam_utils.find_games(), {})


class Gog(Tmp):
    def test_find_games(self) -> None:
        base = "Software\\Wow6432Node\\GOG.com\\Games"
        tree = {
            base: FakeKey(subkeys={"1207": None, "notanumber": None, "2222": None}),
            base + "\\1207": FakeKey({"path": "C:\\GOG Games\\Gäme"}),
            # 2222 has no path value
            base + "\\2222": FakeKey({}),
        }
        with patched(tree):
            self.assertEqual(gog_utils.find_games(), {"1207": Path("C:\\GOG Games\\Gäme")})
        # a game whose key vanished
        del tree[base + "\\2222"]
        with patched(tree):
            self.assertEqual(list(gog_utils.find_games()), ["1207"])
        with patched({}):
            self.assertEqual(gog_utils.find_games(), {})


class Epic(Tmp):
    def launcher(self, data: Path):
        return patched({
            "Software\\Wow6432Node\\Epic Games\\EpicGamesLauncher": FakeKey({"AppDataPath": str(data)})
        })

    def test_manifests(self) -> None:
        data = self.tmp / "Épic"
        manifests = data / "Manifests"
        manifests.mkdir(parents=True)
        (manifests / "a.item").write_text(
            json.dumps({"AppName": "Alpha", "InstallLocation": str(self.tmp / "Alpha")}), encoding="utf-8"
        )
        (manifests / "b.item").write_text("{ broken", encoding="utf-8")
        (manifests / "c.item").write_text(json.dumps({"AppName": "NoLocation"}), encoding="utf-8")
        errors: list = []
        with self.launcher(data):
            found, err = self.quiet(lambda: list(epic_utils.find_epic_games(errors)))
        self.assertEqual(found, [("Alpha", self.tmp / "Alpha")])
        self.assertEqual(len(errors), 2)
        self.assertIn("Unable to parse Epic Games manifest file", err)
        # no error list given
        with self.launcher(data):
            found, _ = self.quiet(lambda: list(epic_utils.find_epic_games()))
        self.assertEqual(len(found), 1)
        # no Manifests folder
        with self.launcher(self.tmp / "nothing"):
            self.assertEqual(list(epic_utils.find_epic_games()), [])
        # no Epic launcher
        with patched({}):
            self.assertEqual(list(epic_utils.find_epic_games()), [])

    def test_legendary(self) -> None:
        config = self.tmp / "cfg"
        (config / "legendary").mkdir(parents=True)
        installed = config / "legendary" / "installed.json"
        installed.write_text(
            json.dumps({"x": {"app_name": "Leg", "install_path": str(self.tmp / "Leg")}}), encoding="utf-8"
        )
        with mock.patch.dict(os.environ, {"XDG_CONFIG_HOME": str(config)}):
            self.assertEqual(list(epic_utils.find_legendary_games()), [("Leg", self.tmp / "Leg")])
            for broken in ("{ nope", json.dumps({"x": {"app_name": "A"}}), json.dumps([1])):
                installed.write_text(broken, encoding="utf-8")
                errors: list = []
                found, err = self.quiet(lambda: list(epic_utils.find_legendary_games(errors)))
                self.assertEqual(found, [])
                self.assertEqual(len(errors), 1, broken)
                self.assertIn("Unable to parse installed games from Legendary", err)
            installed.write_text("{ nope", encoding="utf-8")
            self.quiet(lambda: list(epic_utils.find_legendary_games()))  # no error list
            installed.unlink()
            self.assertEqual(list(epic_utils.find_legendary_games()), [])
        # no XDG_CONFIG_HOME: the home's .config
        with mock.patch.dict(os.environ, {}, clear=False):
            os.environ.pop("XDG_CONFIG_HOME", None)
            with mock.patch.object(Path, "expanduser", return_value=self.tmp / "nohome"):
                self.assertEqual(list(epic_utils.find_legendary_games()), [])

    def test_find_games(self) -> None:
        data = self.tmp / "Epic"
        (data / "Manifests").mkdir(parents=True)
        (data / "Manifests" / "a.item").write_text(
            json.dumps({"AppName": "Alpha", "InstallLocation": "C:\\A"}), encoding="utf-8"
        )
        config = self.tmp / "cfg"
        (config / "legendary").mkdir(parents=True)
        (config / "legendary" / "installed.json").write_text(
            json.dumps({"x": {"app_name": "Leg", "install_path": "C:\\L"}}), encoding="utf-8"
        )
        with self.launcher(data), mock.patch.dict(os.environ, {"XDG_CONFIG_HOME": str(config)}):
            self.assertEqual(epic_utils.find_games(), {"Alpha": Path("C:\\A"), "Leg": Path("C:\\L")})


class Origin(Tmp):
    def mfst(self, name: str, text: str) -> None:
        path = self.tmp / "Origin" / "LocalContent" / "Game ü" / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")

    def test_find_games(self) -> None:
        self.mfst("good.mfst", "?id=OFB-EAST%3a1&dipinstallpath=C%3a%5cOrigin%20Games%5cG")
        self.mfst("steam@steam.mfst", "?id=OFB-EAST:2&dipinstallpath=C:/x")
        self.mfst("noid.mfst", "?dipinstallpath=C:/x")
        self.mfst("nopath.mfst", "?id=OFB-EAST:3")
        with mock.patch.dict(os.environ, {"PROGRAMDATA": str(self.tmp)}):
            games = origin_utils.find_games()
        self.assertEqual(games, {"OFB-EAST:1": Path("C:\\Origin Games\\G")})
        with mock.patch.dict(os.environ, {"PROGRAMDATA": str(self.tmp / "missing")}):
            self.assertEqual(origin_utils.find_games(), {})

    def test_bad_manifest_keeps_the_others(self) -> None:
        # a folder named like a manifest cannot be opened, and raw UTF-8 bytes
        # (0x81 in "Ё") are not valid in the local code page: neither may hide
        # the other games
        (self.tmp / "Origin" / "LocalContent" / "a" / "locked.mfst").mkdir(parents=True)
        self.mfst("good.mfst", "?id=OFB-EAST%3a1&dipinstallpath=C%3a%5cG")
        self.mfst("utf8.mfst", "?id=OFB-EAST:4&dipinstallpath=C:/Игры/Ё")
        with mock.patch.dict(os.environ, {"PROGRAMDATA": str(self.tmp)}):
            games = origin_utils.find_games()
        self.assertEqual(games, {"OFB-EAST:1": Path("C:\\G"), "OFB-EAST:4": Path("C:/Игры/Ё")})


class FakeProc:
    def __init__(self, name):
        self._name = name
        self.killed = False

    def name(self):
        return self._name

    def kill(self):
        self.killed = True


class OriginWatcher(unittest.TestCase):
    def test_kill_origin(self) -> None:
        procs = [FakeProc("Origin.exe"), FakeProc("game.exe")]
        with mock.patch("psutil.process_iter", return_value=procs):
            origin_utils.OriginWatcher(["Game.exe"]).kill_origin()
        self.assertEqual([p.killed for p in procs], [True, False])

    def test_executables_lowercased(self) -> None:
        self.assertEqual(origin_utils.OriginWatcher(["A.EXE", "b.Exe"]).executables, ["a.exe", "b.exe"])
        self.assertEqual(origin_utils.OriginWatcher().executables, [])

    def test_worker_game_alive_then_gone(self) -> None:
        watcher = origin_utils.OriginWatcher(["game.exe"])
        watcher.worker_alive = True
        origin = FakeProc("origin.exe")
        rounds = iter([[FakeProc("GAME.exe")], [FakeProc("other")]])
        sleeps = []

        def process_iter():
            return next(rounds, [origin])

        def sleep(_seconds):
            sleeps.append(1)
            # the game exits for good: the counter (5) runs down
            if len(sleeps) > 8:
                watcher.worker_alive = False

        with mock.patch("psutil.process_iter", process_iter), mock.patch.object(origin_utils.time, "sleep", sleep):
            watcher._workerFunc()
        # 5 rounds without the game after the alive one: Origin killed, loop ends
        self.assertTrue(origin.killed)
        self.assertFalse(watcher.worker_alive)

    def test_spawn_and_stop(self) -> None:
        watcher = origin_utils.OriginWatcher(["game.exe"])
        origin = FakeProc("origin.exe")
        with mock.patch("psutil.process_iter", return_value=[origin]), mock.patch.object(
            origin_utils.time, "sleep", lambda s: None
        ), mock.patch.object(origin_utils.threading, "Thread") as thread:
            self.assertTrue(watcher.spawn_origin_watcher())
            self.assertTrue(origin.killed)
            thread.return_value.start.assert_called_once()
            watcher.stop_origin_watcher()
            thread.return_value.join.assert_called_once_with(10.0)
            self.assertFalse(watcher.worker_alive)


class EaDesktop(Tmp):
    def settings(self, text: str | None, name: str = "user_abc.ini") -> Path:
        folder = self.tmp / "Electronic Arts" / "EA Desktop"
        folder.mkdir(parents=True, exist_ok=True)
        if text is not None:
            (folder / name).write_text(text, encoding="utf-8")
        return folder

    def game(self, install: Path, name: str, xml: str | None) -> None:
        folder = install / name / "__Installer"
        folder.mkdir(parents=True, exist_ok=True)
        if xml is not None:
            (folder / "installerdata.xml").write_text(xml, encoding="utf-8")

    def find(self, errors=None, **env):
        with mock.patch.dict(os.environ, {"LocalAppData": str(self.tmp), **env}):
            return self.quiet(lambda: eadesktop_utils.find_games(errors))

    def test_games(self) -> None:
        install = self.tmp / "Spiele ü"
        self.settings(f"user.downloadinplacedir={install}\n")
        self.game(install, "One", "<x><contentIDs><contentID>1001</contentID><contentID>1002</contentID></contentIDs></x>")
        self.game(install, "NoXml", None)
        self.game(install, "NoContent", "<x><contentIDs></contentIDs></x>")
        self.game(install, "Empty", "<x><contentIDs><contentID></contentID></contentIDs></x>")
        games, _ = self.find()
        self.assertEqual(games, {"1001": install / "One"})

    def test_default_install_folder(self) -> None:
        program_files = self.tmp / "PF"
        install = program_files / "EA Games"
        self.settings("something=else\n")
        self.game(install, "Two", "<x><contentIDs><contentID>2002</contentID></contentIDs></x>")
        games, _ = self.find(ProgramW6432=str(program_files))
        self.assertEqual(games, {"2002": install / "Two"})

    def test_missing_pieces(self) -> None:
        # no EA Desktop folder
        self.assertEqual(self.find()[0], {})
        # no user ini
        self.settings(None)
        self.assertEqual(self.find()[0], {})
        # an install folder that doesn't exist
        self.settings(f"user.downloadinplacedir={self.tmp / 'nowhere'}\n")
        self.assertEqual(self.find()[0], {})

    def test_broken_ini(self) -> None:
        self.settings("not a valid line\n[broken\n")
        errors: list = []
        games, err = self.find(errors)
        self.assertEqual(games, {})
        self.assertEqual(len(errors), 1)
        self.assertIn("Failed to parse EA Desktop games list file", err)
        games, _ = self.find()  # no error list
        self.assertEqual(games, {})


if __name__ == "__main__":
    unittest.main()
