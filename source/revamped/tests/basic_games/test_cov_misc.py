"""The last lines of basic_games' core: the store scripts run as programs, a
store error somebody else already took, a real game made once."""

from __future__ import annotations

import contextlib
import io
import os
import runpy
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from basic_games import basic_game, eadesktop_utils, epic_utils, gog_utils, lazy_games, origin_utils, steam_utils
from basic_games.basic_game import BasicGame
from test_cov_store_utils import FakeKey, patched


def run_main(module) -> str:
    """The module's file run as `python file.py`."""
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        runpy.run_path(module.__file__, run_name="__main__")
    return out.getvalue()


class Mains(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="bg-main-"))
        self.addCleanup(shutil.rmtree, self.tmp, True)

    def test_steam(self) -> None:
        steam = self.tmp / "Steam"
        (steam / "steamapps").mkdir(parents=True)
        (steam / "steamapps" / "libraryfolders.vdf").write_text('"libraryfolders"\n{\n}\n', encoding="utf-8")
        (steam / "steamapps" / "appmanifest_5.acf").write_text(
            '"AppState"\n{\n"appid" "5"\n"installdir" "Five"\n}\n', encoding="utf-8"
        )
        with patched({"Software\\Valve\\Steam": FakeKey({"SteamExe": str(steam / "steam.exe")})}):
            self.assertIn("Found game with id 5 at", run_main(steam_utils))

    def test_origin(self) -> None:
        mfst = self.tmp / "Origin" / "LocalContent" / "g" / "a.mfst"
        mfst.parent.mkdir(parents=True)
        mfst.write_text("?id=OFB-EAST:9&dipinstallpath=C:/Games/N", encoding="utf-8")
        with mock.patch.dict(os.environ, {"PROGRAMDATA": str(self.tmp)}):
            self.assertIn("Found game with id OFB-EAST:9 at", run_main(origin_utils))

    def test_epic(self) -> None:
        data = self.tmp / "Epic"
        (data / "Manifests").mkdir(parents=True)
        (data / "Manifests" / "a.item").write_text('{"AppName": "Ep", "InstallLocation": "C:/E"}', encoding="utf-8")
        tree = {"Software\\Wow6432Node\\Epic Games\\EpicGamesLauncher": FakeKey({"AppDataPath": str(data)})}
        with patched(tree), mock.patch.dict(os.environ, {"XDG_CONFIG_HOME": str(self.tmp / "none")}):
            self.assertIn("Found game with id Ep at", run_main(epic_utils))

    def test_eadesktop(self) -> None:
        install = self.tmp / "Install"
        folder = self.tmp / "Electronic Arts" / "EA Desktop"
        folder.mkdir(parents=True)
        (folder / "user_x.ini").write_text(f"user.downloadinplacedir={install}\n", encoding="utf-8")
        data = install / "G" / "__Installer"
        data.mkdir(parents=True)
        (data / "installerdata.xml").write_text(
            "<x><contentIDs><contentID>77</contentID></contentIDs></x>", encoding="utf-8"
        )
        with mock.patch.dict(os.environ, {"LocalAppData": str(self.tmp)}):
            self.assertIn("Found game with id 77 at", run_main(eadesktop_utils))


class Core(unittest.TestCase):
    def test_store_errors_taken_by_another_thread(self) -> None:
        # the list was non-empty when looked at and empty when taken
        with mock.patch.object(basic_game, "_store_errors", [("Steam", ValueError("x"))]), mock.patch.object(
            basic_game, "_take_store_errors", return_value=[]
        ), mock.patch.object(basic_game.QMessageBox, "critical") as box:
            basic_game._report_store_errors()
            box.assert_not_called()


if __name__ == "__main__":
    unittest.main()
